#include "padwatch.h"

#include <string.h>

static bool same(const struct pad *a, const struct pad *b) {
    if (!a->present && !b->present) {
        return true; /* gone is gone, whoever it was */
    }
    return a->present == b->present && a->vendor == b->vendor && a->product == b->product &&
           memcmp(&a->state, &b->state, sizeof a->state) == 0;
}

uint32_t padwatch_look(struct padwatch *w, uint32_t front, padwatch_tell tell, void *ctx) {
    uint32_t changes, told = 0;
    bool new_front = front != w->front;
    if (w->area == NULL || w->area->magic != PADS_MAGIC) {
        return 0;
    }
    changes = atomic_load(&w->area->changes);
    if (w->looked && changes == w->changes && !new_front) {
        return 0;
    }
    for (uint32_t n = 0; n < PADS_MAX; n++) {
        struct pad now;
        if (!pads_take(w->area, n, &now) || (same(&now, &w->told[n]) && !(new_front && now.present))) {
            continue;
        }
        w->told[n] = now;
        if (front != 0) {
            tell(ctx, front, n, &now);
            told++;
        }
    }
    w->changes = changes, w->front = front, w->looked = true;
    return told;
}
