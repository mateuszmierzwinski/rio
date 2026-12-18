/* handles — see handles.h (plan C0.5). */
#include "core/handles.h"

/* capacity is the table's slot count. */
static uint32_t capacity(const struct handles *h) {
    return 1u << h->slot_bits;
}

/* generation_limit: generations live in the bits above the slot. */
static uint32_t generation_limit(const struct handles *h) {
    return h->slot_bits >= 32u ? 1u : (uint32_t)(1ull << (32u - h->slot_bits));
}

bool handles_init(struct handles *h, void **objs, uint32_t *gens, uint32_t slot_bits) {
    if (h == NULL || objs == NULL || gens == NULL || slot_bits == 0u ||
        slot_bits > HANDLES_MAX_SLOT_BITS) {
        return false;
    }
    *h = (struct handles){objs, gens, slot_bits, 0u, 0u, 0u};
    for (uint32_t i = 0; i < capacity(h); i++) {
        objs[i] = NULL;
        gens[i] = 1u; /* generation 0 is never used: handle 0 stays invalid */
    }
    return true;
}

/* free_slot returns a free slot from the hint on, or capacity when full. */
static uint32_t free_slot(struct handles *h) {
    uint32_t cap = capacity(h);
    for (uint32_t n = 0; n < cap; n++) {
        uint32_t i = (h->hint + n) & (cap - 1u);
        if (h->objs[i] == NULL) {
            h->hint = (i + 1u) & (cap - 1u);
            return i;
        }
    }
    return cap;
}

uint32_t handles_add(struct handles *h, void *obj) {
    if (obj == NULL) {
        return 0;
    }
    uint32_t i = free_slot(h);
    if (i == capacity(h)) {
        h->refused++;
        return 0;
    }
    h->objs[i] = obj;
    h->used++;
    return (h->gens[i] << h->slot_bits) | i;
}

/* slot_of is the slot a live handle names, or capacity when it names none. */
static uint32_t slot_of(const struct handles *h, uint32_t handle) {
    uint32_t i = handle & (capacity(h) - 1u);
    bool live = handle != 0u && h->objs[i] != NULL && (handle >> h->slot_bits) == h->gens[i];
    return live ? i : capacity(h);
}

void *handles_find(const struct handles *h, uint32_t handle) {
    uint32_t i = slot_of(h, handle);
    return i == capacity(h) ? NULL : h->objs[i];
}

void *handles_remove(struct handles *h, uint32_t handle) {
    uint32_t i = slot_of(h, handle);
    if (i == capacity(h)) {
        return NULL;
    }
    void *obj = h->objs[i];
    h->objs[i] = NULL;
    h->gens[i] = (h->gens[i] + 1u) % generation_limit(h);
    if (h->gens[i] == 0u) {
        h->gens[i] = 1u; /* wrap past 0, so no handle is ever 0 */
    }
    h->used--;
    return obj;
}

size_t handles_each(const struct handles *h, bool (*fn)(uint32_t handle, void *obj, void *ctx),
                    void *ctx) {
    size_t seen = 0;
    for (uint32_t i = 0; i < capacity(h); i++) {
        if (h->objs[i] == NULL) {
            continue;
        }
        seen++;
        if (!fn((h->gens[i] << h->slot_bits) | i, h->objs[i], ctx)) {
            break;
        }
    }
    return seen;
}
