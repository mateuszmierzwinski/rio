#include "heard.h"

#include <string.h>

void heard_reset(struct heard *h) {
    memset(h, 0, sizeof *h);
}

void heard_put(struct heard *h, const int16_t *frames, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        int16_t *to = &h->frame[(size_t)((h->written + i) % HEARD_FRAMES) * 2u];
        to[0] = frames[(size_t)i * 2u], to[1] = frames[(size_t)i * 2u + 1u];
    }
    h->written += n;
}

bool heard_window(const struct heard *h, uint32_t queued, int16_t *out, uint32_t window) {
    uint64_t back = (uint64_t)queued + window, first = h->written - back;
    if (back > h->written || back > HEARD_FRAMES) {
        return false;
    }
    for (uint32_t i = 0; i < window; i++) {
        const int16_t *from = &h->frame[(size_t)((first + i) % HEARD_FRAMES) * 2u];
        out[(size_t)i * 2u] = from[0], out[(size_t)i * 2u + 1u] = from[1];
    }
    return true;
}
