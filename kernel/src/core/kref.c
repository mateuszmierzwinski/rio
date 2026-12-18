/* kref — see kref.h (plan C0.5). */
#include "core/kref.h"

static uint64_t misuse;

void kref_init(struct kref *r) {
    r->count = 1u;
}

bool kref_get(struct kref *r) {
    if (r->count == 0u || r->count >= KREF_MAX) {
        misuse++; /* reviving a released object, or about to wrap */
        return false;
    }
    r->count++;
    return true;
}

bool kref_put(struct kref *r, void (*release)(struct kref *r)) {
    if (r->count == 0u) {
        misuse++;
        return false;
    }
    if (--r->count != 0u) {
        return false;
    }
    if (release != 0) {
        release(r);
    }
    return true;
}

uint32_t kref_read(const struct kref *r) {
    return r->count;
}

uint64_t kref_misuse(void) {
    return misuse;
}
