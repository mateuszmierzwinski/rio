#include "drivers/crypto_jh7110.h"


#include "core/errno.h"

#define SPINS 4000000u /* looks at a status bit before the engine is given up on */

static uint32_t reg_read(struct crypto_jh7110 *c, uint32_t offset) {
#ifdef CRYPTO_JH7110_MODEL
    return crypto_jh7110_model_read(c->model, offset);
#else
    return *(volatile uint32_t *)(c->regs + offset);
#endif
}

static void reg_write(struct crypto_jh7110 *c, uint32_t offset, uint32_t value) {
#ifdef CRYPTO_JH7110_MODEL
    crypto_jh7110_model_write(c->model, offset, value, 4);
#else
    *(volatile uint32_t *)(c->regs + offset) = value;
#endif
}

static void reg_write_byte(struct crypto_jh7110 *c, uint32_t offset, uint8_t value) {
#ifdef CRYPTO_JH7110_MODEL
    crypto_jh7110_model_write(c->model, offset, value, 1);
#else
    *(c->regs + offset) = value;
#endif
}

/* Waits until `(register & mask) == want`; false, and counted, when it never is. */
static bool wait_for(struct crypto_jh7110 *c, uint32_t offset, uint32_t mask, uint32_t want) {
    for (uint32_t i = 0; i < SPINS; i++) {
        if ((reg_read(c, offset) & mask) == want) {
            return true;
        }
    }
    c->timeouts++;
    return false;
}

static uint32_t word_at(const uint8_t *p) {
    uint32_t w;
    __builtin_memcpy(&w, p, sizeof w);
    return w;
}

void crypto_jh7110_begin(struct crypto_jh7110 *c, volatile uint8_t *regs) {
    c->regs = regs;
    c->taken = 0;
    c->hashes = c->aes_blocks = c->timeouts = c->found_taken = 0;
    if (regs == NULL && c->model == NULL) {
        return;
    }
    reg_write(c, CRYPTO_AES_CSR, CRYPTO_AES_CSR_RESET);
    reg_write(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_RESET);
}

bool crypto_jh7110_take(struct crypto_jh7110 *c) {
    if (c->regs == NULL && c->model == NULL) {
        return false;
    }
    if (__atomic_test_and_set(&c->taken, __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(&c->found_taken, 1, __ATOMIC_RELAXED);
        return false;
    }
    return true;
}

void crypto_jh7110_give(struct crypto_jh7110 *c) {
    __atomic_clear(&c->taken, __ATOMIC_RELEASE);
}

/* Words in one block of the hash `mode`: the engine works a block off as
 * soon as it has one, and takes nothing meanwhile. */
static uint32_t block_words_of(enum crypto_hash_mode mode) {
    return mode == CRYPTO_HASH_SHA384 || mode == CRYPTO_HASH_SHA512 ? 32u : 16u;
}

int crypto_jh7110_hash_begin(struct crypto_jh7110 *c, enum crypto_hash_mode mode) {
    reg_write(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_RESET);
    if (!wait_for(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_BUSY, 0)) {
        return KERR_IO;
    }
    c->hash_mode = mode;
    c->words_in_block = 0;
    reg_write(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_MODE(mode) | CRYPTO_HASH_CSR_START | CRYPTO_HASH_CSR_FIRST);
    return KERR_OK;
}

int crypto_jh7110_hash_feed(struct crypto_jh7110 *c, const void *data, size_t len) {
    const uint8_t *bytes = data;
    size_t words = len / 4u;
    uint32_t block = block_words_of(c->hash_mode);
    for (size_t i = 0; i < words; i++) {
        reg_write(c, CRYPTO_HASH_DATA, word_at(bytes + i * 4u));
        if (++c->words_in_block == block) {
            c->words_in_block = 0;
            if (!wait_for(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_BUSY, 0)) {
                return KERR_IO;
            }
        }
    }
    for (size_t i = words * 4u; i < len; i++) {
        reg_write_byte(c, CRYPTO_HASH_DATA, bytes[i]);
    }
    return KERR_OK;
}

int crypto_jh7110_hash_end(struct crypto_jh7110 *c, uint8_t *out, uint32_t out_words) {
    reg_write(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_MODE(c->hash_mode) | CRYPTO_HASH_CSR_START | CRYPTO_HASH_CSR_FINAL);
    if (!wait_for(c, CRYPTO_HASH_CSR, CRYPTO_HASH_CSR_BUSY, 0)) {
        return KERR_IO;
    }
    for (uint32_t i = 0; i < out_words; i++) {
        uint32_t w = reg_read(c, CRYPTO_HASH_DIGEST);
        __builtin_memcpy(out + i * 4u, &w, sizeof w);
    }
    c->hashes++;
    return KERR_OK;
}

int crypto_jh7110_hash(struct crypto_jh7110 *c, enum crypto_hash_mode mode, const void *data, size_t len, uint8_t *out,
                       uint32_t out_words) {
    int rc = crypto_jh7110_hash_begin(c, mode);
    rc = rc == KERR_OK ? crypto_jh7110_hash_feed(c, data, len) : rc;
    return rc == KERR_OK ? crypto_jh7110_hash_end(c, out, out_words) : rc;
}

/* The key length as the engine's key mode; 3 for a length it has none for. */
static uint32_t key_mode_of(uint32_t key_len) {
    switch (key_len) {
    case 16:
        return 0;
    case 24:
        return 1;
    case 32:
        return 2;
    default:
        return 3;
    }
}

int crypto_jh7110_aes_begin(struct crypto_jh7110 *c, const uint8_t *key, uint32_t key_len, enum crypto_aes_mode mode,
                            bool decrypt, const uint8_t *iv) {
    uint32_t key_mode = key_mode_of(key_len);
    if (key_mode > 2u || (mode != CRYPTO_AES_ECB && iv == NULL)) {
        return KERR_INVAL;
    }
    reg_write(c, CRYPTO_AES_CSR, CRYPTO_AES_CSR_RESET);
    reg_write(c, CRYPTO_AES_CSR,
              CRYPTO_AES_CSR_KEYMODE(key_mode) | CRYPTO_AES_CSR_MODE(mode) | (decrypt ? CRYPTO_AES_CSR_DECRYPT : 0u));
    for (uint32_t i = 0; i < key_len / 4u; i++) {
        reg_write(c, CRYPTO_AES_KEY + i * 4u, word_at(key + i * 4u));
    }
    if (!wait_for(c, CRYPTO_AES_CSR, CRYPTO_AES_CSR_KEY_READY, CRYPTO_AES_CSR_KEY_READY)) {
        return KERR_IO;
    }
    for (uint32_t i = 0; mode != CRYPTO_AES_ECB && i < 4u; i++) {
        reg_write(c, CRYPTO_AES_IV + i * 4u, word_at(iv + i * 4u));
    }
    return KERR_OK;
}

int crypto_jh7110_aes_blocks(struct crypto_jh7110 *c, const uint8_t *in, uint8_t *out, size_t blocks) {
    for (size_t b = 0; b < blocks; b++) {
        for (uint32_t i = 0; i < 4u; i++) {
            reg_write(c, CRYPTO_AES_DATA, word_at(in + b * CRYPTO_AES_BLOCK + i * 4u));
        }
        if (!wait_for(c, CRYPTO_AES_CSR, CRYPTO_AES_CSR_BUSY, 0)) {
            return KERR_IO;
        }
        for (uint32_t i = 0; i < 4u; i++) {
            uint32_t w = reg_read(c, CRYPTO_AES_DATA);
            __builtin_memcpy(out + b * CRYPTO_AES_BLOCK + i * 4u, &w, sizeof w);
        }
    }
    c->aes_blocks += blocks;
    return KERR_OK;
}

void crypto_jh7110_aes_end(struct crypto_jh7110 *c) {
    reg_write(c, CRYPTO_AES_CSR, CRYPTO_AES_CSR_RESET);
}
