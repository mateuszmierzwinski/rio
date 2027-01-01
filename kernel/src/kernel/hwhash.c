#include "kernel/hwhash.h"

#include "core/errno.h"

static struct crypto_jh7110 *the_engine;
static uint64_t by_engine, by_processor;

void hwhash_use(struct crypto_jh7110 *engine) {
    __atomic_store_n(&the_engine, engine, __ATOMIC_RELEASE);
}

void hwhash_counts(uint64_t *engine, uint64_t *processor) {
    *engine = __atomic_load_n(&by_engine, __ATOMIC_RELAXED);
    *processor = __atomic_load_n(&by_processor, __ATOMIC_RELAXED);
}

void hwhash_begin(struct hwhash *h, bool may_use_engine) {
    struct crypto_jh7110 *engine = may_use_engine ? __atomic_load_n(&the_engine, __ATOMIC_ACQUIRE) : NULL;
    h->engine = NULL;
    h->carried = 0;
    h->failed = KERR_OK;
    if (engine != NULL && crypto_jh7110_take(engine)) {
        if (crypto_jh7110_hash_begin(engine, CRYPTO_HASH_SHA256) == KERR_OK) {
            h->engine = engine;
            return;
        }
        crypto_jh7110_give(engine);
    }
    sha256_init(&h->soft);
}

/* `len` bytes to the engine, whole words only: what is left over waits in the carry. */
static void feed_whole_words(struct hwhash *h, const uint8_t *data, size_t len) {
    size_t whole = len & ~(size_t)3u;
    while (h->carried != 0u && h->carried < 4u && len != 0u) {
        h->carry[h->carried++] = *data++;
        len--;
        whole = len & ~(size_t)3u;
    }
    if (h->carried == 4u) {
        h->failed = crypto_jh7110_hash_feed(h->engine, h->carry, 4);
        h->carried = 0;
    }
    if (h->failed == KERR_OK && whole != 0u) {
        h->failed = crypto_jh7110_hash_feed(h->engine, data, whole);
    }
    for (size_t i = whole; i < len; i++) {
        h->carry[h->carried++] = data[i];
    }
}

void hwhash_update(struct hwhash *h, const void *data, size_t len) {
    if (h->engine == NULL) {
        sha256_update(&h->soft, data, len);
    } else if (h->failed == KERR_OK) {
        feed_whole_words(h, data, len);
    }
}

int hwhash_final(struct hwhash *h, uint8_t out[SHA256_DIGEST]) {
    int rc = h->failed;
    if (h->engine == NULL) {
        sha256_final(&h->soft, out);
        __atomic_fetch_add(&by_processor, 1, __ATOMIC_RELAXED);
        return KERR_OK;
    }
    rc = rc == KERR_OK ? crypto_jh7110_hash_feed(h->engine, h->carry, h->carried) : rc;
    rc = rc == KERR_OK ? crypto_jh7110_hash_end(h->engine, out, SHA256_DIGEST / 4u) : rc;
    crypto_jh7110_give(h->engine);
    if (rc != KERR_OK) {
        hwhash_use(NULL); /* an engine that failed once is not asked again */
        return KERR_IO;
    }
    __atomic_fetch_add(&by_engine, 1, __ATOMIC_RELAXED);
    return KERR_OK;
}
