#include "core/deadlines.h"

#include <stddef.h>

static void heap_put(struct deadline_heap *h, uint32_t pos, uint64_t at, uint16_t slot) {
    h->at[pos] = at;
    h->slot[pos] = slot;
    h->where[slot] = (uint16_t)(pos + 1u);
}

/* Moves the entry at `pos` towards the top while it is sooner than its parent. */
static void heap_up(struct deadline_heap *h, uint32_t pos) {
    uint64_t at = h->at[pos];
    uint16_t slot = h->slot[pos];
    while (pos != 0 && h->at[(pos - 1u) / 2u] > at) {
        uint32_t parent = (pos - 1u) / 2u;
        heap_put(h, pos, h->at[parent], h->slot[parent]);
        pos = parent;
    }
    heap_put(h, pos, at, slot);
}

/* Moves it towards the leaves while a child is sooner. */
static void heap_down(struct deadline_heap *h, uint32_t pos) {
    uint64_t at = h->at[pos];
    uint16_t slot = h->slot[pos];
    for (;;) {
        uint32_t child = 2u * pos + 1u;
        if (child + 1u < h->n && h->at[child + 1u] < h->at[child]) {
            child++;
        }
        if (child >= h->n || h->at[child] >= at) {
            break;
        }
        heap_put(h, pos, h->at[child], h->slot[child]);
        pos = child;
    }
    heap_put(h, pos, at, slot);
}

/* Takes the entry at `pos` out: the last one takes its place and settles. */
static void heap_remove(struct deadline_heap *h, uint32_t pos) {
    uint32_t last = h->n - 1u;
    h->where[h->slot[pos]] = 0;
    h->n = last;
    if (pos != last) {
        heap_put(h, pos, h->at[last], h->slot[last]);
        heap_up(h, pos);
        heap_down(h, h->where[h->slot[last]] - 1u);
    }
}

void deadline_heap_set(struct deadline_heap *h, uint32_t slot, uint64_t at) {
    uint32_t pos;
    if (slot >= DEADLINES_SLOTS || at == 0) {
        return;
    }
    if (h->where[slot] == 0) {
        heap_put(h, h->n, at, (uint16_t)slot);
        h->n++;
        heap_up(h, h->n - 1u);
        return;
    }
    pos = h->where[slot] - 1u;
    h->at[pos] = at;
    heap_up(h, pos);
    heap_down(h, h->where[slot] - 1u);
}

uint64_t deadline_heap_soonest(struct deadline_heap *h, deadline_still still, void *ctx) {
    while (h->n != 0 && !still(ctx, h->slot[0], h->at[0])) {
        heap_remove(h, 0);
    }
    return h->n != 0 ? h->at[0] : 0;
}

uint32_t deadline_heap_take_due(struct deadline_heap *h, uint64_t now, deadline_still still, void *ctx) {
    uint32_t slot;
    if (deadline_heap_soonest(h, still, ctx) == 0 || h->at[0] > now) {
        return DEADLINES_NONE;
    }
    slot = h->slot[0];
    heap_remove(h, 0);
    return slot;
}
