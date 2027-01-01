/* crypto_jh7110 — the JH7110's crypto engine (plan K11.2; Matt, 2026-12-31:
 * "import crypto with hardware acceleration where available on this chip").
 *
 * One block at crypto@16000000 with an AES part (ECB, CBC, CTR; 128, 192 and
 * 256-bit keys) and a hash part (SHA-224/256/384/512, SM3). Its registers and
 * the order they are driven in are facts read from Linux's driver for the
 * same block (drivers/crypto/starfive, GPL-2.0: read with Matt's word of
 * 2027-01-01, nothing copied); its place, clocks and reset come from the
 * device tree's own node ("starfive,jh7110-crypto").
 *
 * The engine is fed here word by word by a processor, with no DMA and no
 * interrupt (StarFive's own branch of that driver shows the hash part can be
 * fed so): a caller asks, waits and has its answer. There is one engine, so
 * one caller at a time: `crypto_jh7110_take` says whether it was free, and a
 * caller that finds it taken does the work in software.
 *
 * The steps reach the registers through two small functions, so a host test
 * plays the block with a model that really hashes and really encrypts. */
#ifndef MINIKERN_DRIVERS_CRYPTO_JH7110_H
#define MINIKERN_DRIVERS_CRYPTO_JH7110_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/fdt.h"

/* Registers, as byte offsets. */
#define CRYPTO_ALG_CR 0x000u
#define CRYPTO_ALG_FIFO 0x004u
#define CRYPTO_DMA_IN_LEN 0x010u
#define CRYPTO_AES_DATA 0x100u
#define CRYPTO_AES_KEY 0x104u /* eight words from here */
#define CRYPTO_AES_CSR 0x124u
#define CRYPTO_AES_IV 0x128u /* four words from here */
#define CRYPTO_HASH_CSR 0x300u
#define CRYPTO_HASH_DATA 0x304u
#define CRYPTO_HASH_DIGEST 0x308u

#define CRYPTO_AES_CSR_DECRYPT (1u << 0)
#define CRYPTO_AES_CSR_KEYMODE(n) ((uint32_t)(n) << 1)
#define CRYPTO_AES_CSR_BUSY (1u << 3)
#define CRYPTO_AES_CSR_DONE (1u << 4)
#define CRYPTO_AES_CSR_KEY_READY (1u << 5)
#define CRYPTO_AES_CSR_RESET (1u << 6)
#define CRYPTO_AES_CSR_MODE(n) ((uint32_t)(n) << 9)

#define CRYPTO_HASH_CSR_START (1u << 0)
#define CRYPTO_HASH_CSR_RESET (1u << 1)
#define CRYPTO_HASH_CSR_FIRST (1u << 3)
#define CRYPTO_HASH_CSR_MODE(n) ((uint32_t)(n) << 4)
#define CRYPTO_HASH_CSR_FINAL (1u << 8)
#define CRYPTO_HASH_CSR_BUSY (1u << 16)

enum crypto_aes_mode { CRYPTO_AES_ECB = 0, CRYPTO_AES_CBC = 1, CRYPTO_AES_CTR = 4 };
enum crypto_hash_mode {
    CRYPTO_HASH_SM3 = 0,
    CRYPTO_HASH_SHA224 = 3,
    CRYPTO_HASH_SHA256 = 4,
    CRYPTO_HASH_SHA384 = 5,
    CRYPTO_HASH_SHA512 = 6,
};

#define CRYPTO_AES_BLOCK 16u

struct crypto_jh7110 {
    volatile uint8_t *regs; /* NULL: no block */
    void *model;            /* a host test's engine; NULL on the board */
    uint8_t taken;          /* one caller at a time */
    enum crypto_hash_mode hash_mode; /* of the digest being made */
    uint32_t words_in_block; /* fed into the block the engine is gathering */
    uint64_t hashes;        /* digests made */
    uint64_t aes_blocks;    /* blocks through the AES part */
    uint64_t timeouts;      /* waits the engine did not end */
    uint64_t found_taken;   /* callers that found it in use */
};

/* The block, as it is after a reset of its two parts. */
void crypto_jh7110_begin(struct crypto_jh7110 *c, volatile uint8_t *regs);

/* The engine for one caller: true when it was free (and there is one). The
 * caller gives it back. */
bool crypto_jh7110_take(struct crypto_jh7110 *c);
void crypto_jh7110_give(struct crypto_jh7110 *c);

/* A digest made piece by piece. The engine works a block off as soon as it
 * has one and takes nothing meanwhile, so the feed waits for it after each
 * block (found on the board, 2027-01-01: fed without that wait, anything
 * longer than a block comes out wrong). Every piece but the last is a
 * multiple of four bytes. `end` writes `out_words` 32-bit words of the
 * digest, in the digest's own byte order. KERR_OK, or KERR_IO when the
 * engine did not answer. The engine must be taken. */
int crypto_jh7110_hash_begin(struct crypto_jh7110 *c, enum crypto_hash_mode mode);
int crypto_jh7110_hash_feed(struct crypto_jh7110 *c, const void *data, size_t len);
int crypto_jh7110_hash_end(struct crypto_jh7110 *c, uint8_t *out, uint32_t out_words);

/* The digest of one buffer. */
int crypto_jh7110_hash(struct crypto_jh7110 *c, enum crypto_hash_mode mode, const void *data, size_t len, uint8_t *out,
                       uint32_t out_words);

/* AES set up for a run of blocks: the key (16, 24 or 32 bytes), the mode and
 * direction, and for CBC and CTR the 16 bytes of `iv` (NULL for ECB).
 * KERR_INVAL for another key length, KERR_IO when the engine did not take
 * the key. The engine must be taken. */
int crypto_jh7110_aes_begin(struct crypto_jh7110 *c, const uint8_t *key, uint32_t key_len, enum crypto_aes_mode mode,
                            bool decrypt, const uint8_t *iv);

/* `blocks` 16-byte blocks from `in` to `out` (which may be the same place). */
int crypto_jh7110_aes_blocks(struct crypto_jh7110 *c, const uint8_t *in, uint8_t *out, size_t blocks);

/* The AES part reset, so that no key stays in it. */
void crypto_jh7110_aes_end(struct crypto_jh7110 *c);

/* The block found in the device tree, clocked, released and begun.
 * KERR_NOENT when the tree has no such node. */
int crypto_jh7110_init(struct crypto_jh7110 *c, const struct fdt *fdt);

/* What a host test supplies in place of the registers. */
uint32_t crypto_jh7110_model_read(void *model, uint32_t offset);
void crypto_jh7110_model_write(void *model, uint32_t offset, uint32_t value, uint32_t bytes);

#endif
