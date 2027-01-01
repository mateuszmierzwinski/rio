/* The crypto engine's steps and the engine-or-processor SHA-256, against a
 * model of the block that really hashes and really encrypts, and that spoils
 * its digest when it is fed while it works a block off (as the chip does). */
#include <string.h>

#include "core/errno.h"
#include "drivers/crypto_jh7110.h"
#include "kernel/hwhash.h"
#include "ktest.h"
#include "lib/sha256.h"

/* AES for the model: encryption only, from FIPS 197, its S-box worked out at the start. */
static uint8_t sbox[256];

static uint8_t times(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (int i = 0; i < 8; i++) {
        p ^= (b & 1u) ? a : 0u;
        a = (uint8_t)((a << 1) ^ ((a & 0x80u) ? 0x1bu : 0u));
        b >>= 1;
    }
    return p;
}

static void make_the_sbox(void) {
    for (int x = 0; x < 256; x++) {
        uint8_t inverse = 0, s;
        for (int y = 1; y < 256 && x != 0; y++) {
            if (times((uint8_t)x, (uint8_t)y) == 1u) {
                inverse = (uint8_t)y;
                break;
            }
        }
        s = inverse;
        for (int i = 0; i < 4; i++) {
            inverse = (uint8_t)((inverse << 1) | (inverse >> 7));
            s ^= inverse;
        }
        sbox[x] = s ^ 0x63u;
    }
}

static void aes_encrypt(const uint8_t *key, uint32_t key_len, const uint8_t in[16], uint8_t out[16]) {
    uint8_t w[240], s[16], t[16], rcon = 1;
    uint32_t nk = key_len / 4u, rounds = nk + 6u, total = 16u * (rounds + 1u);
    memcpy(w, key, key_len);
    for (uint32_t i = key_len; i < total; i += 4u) {
        uint8_t v[4] = {w[i - 4], w[i - 3], w[i - 2], w[i - 1]};
        if ((i / 4u) % nk == 0u) {
            uint8_t first = v[0];
            v[0] = sbox[v[1]] ^ rcon;
            v[1] = sbox[v[2]];
            v[2] = sbox[v[3]];
            v[3] = sbox[first];
            rcon = times(rcon, 2);
        } else if (nk > 6u && (i / 4u) % nk == 4u) {
            for (int k = 0; k < 4; k++) {
                v[k] = sbox[v[k]];
            }
        }
        for (int k = 0; k < 4; k++) {
            w[i + (uint32_t)k] = w[i - key_len + (uint32_t)k] ^ v[k];
        }
    }
    for (int i = 0; i < 16; i++) {
        s[i] = in[i] ^ w[i];
    }
    for (uint32_t r = 1; r <= rounds; r++) {
        for (int i = 0; i < 16; i++) {
            t[i] = sbox[s[(i + 4 * (i % 4)) % 16]]; /* bytes substituted, rows shifted */
        }
        for (int c = 0; c < 4 && r != rounds; c++) {
            uint8_t *m = t + 4 * c, a0 = m[0], a1 = m[1], a2 = m[2], a3 = m[3];
            m[0] = times(a0, 2) ^ times(a1, 3) ^ a2 ^ a3;
            m[1] = a0 ^ times(a1, 2) ^ times(a2, 3) ^ a3;
            m[2] = a0 ^ a1 ^ times(a2, 2) ^ times(a3, 3);
            m[3] = times(a0, 3) ^ a1 ^ a2 ^ times(a3, 2);
        }
        for (int i = 0; i < 16; i++) {
            s[i] = t[i] ^ w[16u * r + (uint32_t)i];
        }
    }
    memcpy(out, s, 16);
}

/* The block, played. */
struct model {
    uint8_t message[70000];
    uint32_t message_len, in_block;
    bool working, spoiled, stuck;
    uint8_t digest[32];
    uint32_t digest_at;
    uint32_t aes_csr;
    uint8_t key[32], iv[16], block_in[16], block_out[16];
    uint32_t key_words, in_at, out_at;
};
static struct model m;
static struct crypto_jh7110 engine;

uint32_t crypto_jh7110_model_read(void *model, uint32_t offset) {
    struct model *b = model;
    uint32_t w = 0;
    if (offset == CRYPTO_HASH_CSR) {
        bool was = b->working;
        b->working = false; /* a block is worked off by the time it is looked at twice */
        return (was || b->stuck) ? CRYPTO_HASH_CSR_BUSY : 0u;
    }
    if (offset == CRYPTO_HASH_DIGEST) {
        memcpy(&w, b->digest + b->digest_at, 4);
        b->digest_at += 4u;
    } else if (offset == CRYPTO_AES_CSR) {
        w = b->aes_csr | (b->key_words >= 4u ? CRYPTO_AES_CSR_KEY_READY : 0u);
    } else if (offset == CRYPTO_AES_DATA) {
        memcpy(&w, b->block_out + b->out_at, 4);
        b->out_at = (b->out_at + 4u) % 16u;
    }
    return w;
}

static void model_hash_byte(struct model *b, uint8_t byte) {
    b->spoiled = b->spoiled || b->working;
    b->message[b->message_len++] = byte;
    if (++b->in_block == 64u) {
        b->in_block = 0;
        b->working = true;
    }
}

static void model_aes_block(struct model *b) {
    uint32_t mode = (b->aes_csr >> 9) & 7u, key_len = 16u + 8u * ((b->aes_csr >> 1) & 3u);
    uint8_t x[16];
    memcpy(x, mode == CRYPTO_AES_CTR ? b->iv : b->block_in, 16);
    for (int i = 0; i < 16 && mode == CRYPTO_AES_CBC; i++) {
        x[i] ^= b->iv[i];
    }
    aes_encrypt(b->key, key_len, x, b->block_out);
    for (int i = 0; i < 16 && mode == CRYPTO_AES_CTR; i++) {
        b->block_out[i] ^= b->block_in[i];
    }
    if (mode == CRYPTO_AES_CBC) {
        memcpy(b->iv, b->block_out, 16);
    }
    for (int i = 15; i >= 0 && mode == CRYPTO_AES_CTR; i--) {
        if (++b->iv[i] != 0u) {
            break;
        }
    }
}

void crypto_jh7110_model_write(void *model, uint32_t offset, uint32_t value, uint32_t bytes) {
    struct model *b = model;
    if (offset == CRYPTO_HASH_CSR && (value & CRYPTO_HASH_CSR_RESET) != 0u) {
        b->message_len = b->in_block = b->digest_at = 0;
        b->working = b->spoiled = false;
    } else if (offset == CRYPTO_HASH_CSR && (value & CRYPTO_HASH_CSR_FINAL) != 0u) {
        sha256(b->message, b->message_len, b->digest);
        b->digest[0] ^= b->spoiled ? 0xffu : 0u;
    } else if (offset == CRYPTO_HASH_DATA) {
        for (uint32_t i = 0; i < bytes; i++) {
            model_hash_byte(b, (uint8_t)(value >> (8u * i)));
        }
    } else if (offset == CRYPTO_AES_CSR) {
        b->aes_csr = value & ~CRYPTO_AES_CSR_RESET;
        b->key_words = (value & CRYPTO_AES_CSR_RESET) != 0u ? 0u : b->key_words;
        b->in_at = b->out_at = 0;
    } else if (offset >= CRYPTO_AES_KEY && offset < CRYPTO_AES_CSR) {
        memcpy(b->key + (offset - CRYPTO_AES_KEY), &value, 4);
        b->key_words++;
    } else if (offset >= CRYPTO_AES_IV && offset < CRYPTO_AES_IV + 16u) {
        memcpy(b->iv + (offset - CRYPTO_AES_IV), &value, 4);
    } else if (offset == CRYPTO_AES_DATA) {
        memcpy(b->block_in + b->in_at, &value, 4);
        b->in_at = (b->in_at + 4u) % 16u;
        if (b->in_at == 0u) {
            model_aes_block(b);
        }
    }
}

static uint8_t text[66000];

static void begin(void) {
    memset(&m, 0, sizeof m);
    memset(&engine, 0, sizeof engine);
    engine.model = &m;
    crypto_jh7110_begin(&engine, NULL);
    for (uint32_t i = 0; i < sizeof text; i++) {
        text[i] = (uint8_t)(i * 31u + 7u);
    }
}

static bool hashes_right(uint32_t len) {
    uint8_t want[32], got[32] = {0};
    sha256(text, len, want);
    return crypto_jh7110_hash(&engine, CRYPTO_HASH_SHA256, text, len, got, 8) == KERR_OK && memcmp(want, got, 32) == 0;
}

static void test_a_digest_of_any_length_is_the_processors(void) {
    begin();
    KTEST_CHECK(hashes_right(0) && hashes_right(3) && hashes_right(64) && hashes_right(67) && hashes_right(128));
    KTEST_CHECK(hashes_right(65536) && hashes_right(65539) && engine.hashes == 7u && engine.timeouts == 0u);
}

static void test_the_model_spoils_a_digest_fed_without_the_wait(void) {
    begin();
    crypto_jh7110_model_write(&m, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_RESET, 4);
    for (uint32_t i = 0; i < 32u; i++) {
        crypto_jh7110_model_write(&m, CRYPTO_HASH_DATA, 0, 4);
    }
    KTEST_CHECK(m.spoiled); /* so the test above proves the feed waits */
}

static void test_an_engine_that_never_ends_is_an_error_not_a_hang(void) {
    uint8_t got[32];
    begin();
    m.stuck = true;
    KTEST_CHECK(crypto_jh7110_hash(&engine, CRYPTO_HASH_SHA256, text, 64, got, 8) == KERR_IO && engine.timeouts == 1u);
}

static void test_the_published_aes_blocks(void) {
    static const uint8_t want128[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    static const uint8_t want256[16] = {0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf, 0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89};
    uint8_t key[32], block[16], out[16];
    begin();
    make_the_sbox();
    for (uint32_t i = 0; i < 32u; i++) {
        key[i] = (uint8_t)i;
        block[i % 16u] = (uint8_t)((i % 16u) * 0x11u);
    }
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 16, CRYPTO_AES_ECB, false, NULL) == KERR_OK);
    KTEST_CHECK(crypto_jh7110_aes_blocks(&engine, block, out, 1) == KERR_OK && memcmp(out, want128, 16) == 0);
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 32, CRYPTO_AES_ECB, false, NULL) == KERR_OK);
    KTEST_CHECK(crypto_jh7110_aes_blocks(&engine, block, out, 1) == KERR_OK && memcmp(out, want256, 16) == 0);
    crypto_jh7110_aes_end(&engine);
    KTEST_CHECK(m.key_words == 0u && engine.aes_blocks == 2u); /* no key stays in it */
}

static void test_chained_and_counted_modes_take_their_start(void) {
    uint8_t key[16] = {1, 2, 3}, iv[16] = {9, 8, 7}, in[32] = {5, 6}, out[32], first[16], x[16];
    begin();
    make_the_sbox();
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 16, CRYPTO_AES_CBC, false, iv) == KERR_OK);
    KTEST_CHECK(crypto_jh7110_aes_blocks(&engine, in, out, 2) == KERR_OK);
    for (int i = 0; i < 16; i++) {
        x[i] = in[i] ^ iv[i];
    }
    aes_encrypt(key, 16, x, first);
    KTEST_CHECK(memcmp(out, first, 16) == 0 && memcmp(out + 16, first, 16) != 0);
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 16, CRYPTO_AES_CTR, false, iv) == KERR_OK);
    KTEST_CHECK(crypto_jh7110_aes_blocks(&engine, in, out, 1) == KERR_OK);
    aes_encrypt(key, 16, iv, first);
    KTEST_CHECK((out[0] ^ in[0]) == first[0] && (out[15] ^ in[15]) == first[15]);
}

static void test_what_the_engine_cannot_be_asked(void) {
    uint8_t key[32] = {0}, iv[16] = {0};
    begin();
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 20, CRYPTO_AES_ECB, false, NULL) == KERR_INVAL);
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 16, CRYPTO_AES_CBC, false, NULL) == KERR_INVAL);
    KTEST_CHECK(crypto_jh7110_aes_begin(&engine, key, 24, CRYPTO_AES_CBC, true, iv) == KERR_OK);
    KTEST_CHECK((m.aes_csr & CRYPTO_AES_CSR_DECRYPT) != 0u && ((m.aes_csr >> 1) & 3u) == 1u);
}

static void test_one_caller_at_a_time(void) {
    struct crypto_jh7110 none = {0};
    begin();
    KTEST_CHECK(crypto_jh7110_take(&engine) && !crypto_jh7110_take(&engine) && engine.found_taken == 1u);
    crypto_jh7110_give(&engine);
    KTEST_CHECK(crypto_jh7110_take(&engine) && !crypto_jh7110_take(&none)); /* and no engine is never had */
    crypto_jh7110_give(&engine);
}

/* `len` bytes through hwhash in pieces of `piece`; true when it is the processor's digest. */
static bool pieces_hash_right(uint32_t len, uint32_t piece, bool engine_allowed) {
    struct hwhash h;
    uint8_t want[32], got[32] = {0};
    sha256(text, len, want);
    hwhash_begin(&h, engine_allowed);
    for (uint32_t at = 0; at < len; at += piece) {
        hwhash_update(&h, text + at, len - at < piece ? len - at : piece);
    }
    return hwhash_final(&h, got) == KERR_OK && memcmp(want, got, 32) == 0;
}

static void test_long_hashes_go_to_the_engine_in_any_pieces(void) {
    uint64_t by_engine = 0, by_processor = 0, before = 0;
    begin();
    hwhash_counts(&before, &by_processor);
    hwhash_use(&engine);
    KTEST_CHECK(pieces_hash_right(1000, 1, true) && pieces_hash_right(1001, 3, true) && pieces_hash_right(4099, 5, true));
    KTEST_CHECK(pieces_hash_right(65536, 65536, true) && pieces_hash_right(66000, 4096, true) && pieces_hash_right(0, 1, true));
    hwhash_counts(&by_engine, &by_processor);
    KTEST_CHECK(by_engine - before == 6u && engine.hashes == 6u && engine.taken == 0u);
}

static void test_a_taken_or_forbidden_engine_means_the_processor(void) {
    uint64_t by_engine = 0, before = 0, after = 0;
    begin();
    hwhash_use(&engine);
    hwhash_counts(&by_engine, &before);
    KTEST_CHECK(crypto_jh7110_take(&engine) && pieces_hash_right(5000, 64, true)); /* taken by another */
    crypto_jh7110_give(&engine);
    KTEST_CHECK(pieces_hash_right(5000, 64, false)); /* not allowed */
    hwhash_use(NULL);
    KTEST_CHECK(pieces_hash_right(5000, 64, true)); /* none */
    hwhash_counts(&by_engine, &after);
    KTEST_CHECK(after - before == 3u && engine.hashes == 0u);
}

static void test_an_engine_that_fails_is_said_and_not_asked_again(void) {
    struct hwhash h;
    uint8_t got[32] = {0};
    begin();
    hwhash_use(&engine);
    hwhash_begin(&h, true);
    m.stuck = true; /* it dies on the way */
    hwhash_update(&h, text, 256);
    KTEST_CHECK(hwhash_final(&h, got) == KERR_IO && engine.taken == 0u);
    m.stuck = false;
    KTEST_CHECK(pieces_hash_right(256, 64, true) && engine.hashes == 0u); /* by the processor from here */
}

int main(void) {
    KTEST_RUN(test_a_digest_of_any_length_is_the_processors);
    KTEST_RUN(test_the_model_spoils_a_digest_fed_without_the_wait);
    KTEST_RUN(test_an_engine_that_never_ends_is_an_error_not_a_hang);
    KTEST_RUN(test_the_published_aes_blocks);
    KTEST_RUN(test_chained_and_counted_modes_take_their_start);
    KTEST_RUN(test_what_the_engine_cannot_be_asked);
    KTEST_RUN(test_one_caller_at_a_time);
    KTEST_RUN(test_long_hashes_go_to_the_engine_in_any_pieces);
    KTEST_RUN(test_a_taken_or_forbidden_engine_means_the_processor);
    KTEST_RUN(test_an_engine_that_fails_is_said_and_not_asked_again);
    return ktest_failures();
}
