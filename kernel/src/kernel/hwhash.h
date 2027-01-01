/* hwhash — SHA-256 by the chip's crypto engine when there is one and it is
 * free, by the processor otherwise (plan K11.2).
 *
 * The engine does SHA-256 about three times as fast as this kernel's own
 * code (measured on the board, 2027-01-01: 73 against 25 MiB a second), so
 * the long hashes go to it: a program file's, when its area is decided. It
 * is one engine: a hash that finds it taken is done by the processor, and so
 * is every hash on a machine without the engine or with one that answered
 * its questions wrongly at boot. */
#ifndef MINIKERN_KERNEL_HWHASH_H
#define MINIKERN_KERNEL_HWHASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "drivers/crypto_jh7110.h"
#include "lib/sha256.h"

struct hwhash {
    struct sha256 soft;          /* the processor's, when the engine is not had */
    struct crypto_jh7110 *engine; /* NULL: by the processor */
    uint8_t carry[4];            /* bytes waiting to make a whole word */
    uint32_t carried;
    int failed;                  /* the engine's error, kept for the end */
};

/* The engine the long hashes go to from now on (NULL: none). */
void hwhash_use(struct crypto_jh7110 *engine);

/* A SHA-256 begun: on the engine when `may_use_engine` and it is to be had. */
void hwhash_begin(struct hwhash *h, bool may_use_engine);
void hwhash_update(struct hwhash *h, const void *data, size_t len);

/* The digest, and the engine given back. KERR_IO when the engine failed on
 * the way: the digest is then not written, the engine is not used again,
 * and the caller hashes anew (which will be by the processor). */
int hwhash_final(struct hwhash *h, uint8_t out[SHA256_DIGEST]);

/* How many hashes each did, for `/proc/hwcrypto`. */
void hwhash_counts(uint64_t *by_engine, uint64_t *by_processor);

#endif
