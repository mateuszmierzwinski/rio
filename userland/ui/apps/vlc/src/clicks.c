#include "clicks.h"

/* Whether a press at (x, y) at `now_ms` is the second of the one that waits. */
static bool is_the_second(const struct clicks *c, int64_t now_ms, int32_t x, int32_t y) {
    int32_t dx = x - c->x, dy = y - c->y;
    return c->waiting && now_ms - c->at_ms < CLICKS_MS && dx >= -CLICKS_REACH && dx <= CLICKS_REACH &&
           dy >= -CLICKS_REACH && dy <= CLICKS_REACH;
}

enum clicks_said clicks_press(struct clicks *c, int64_t now_ms, int32_t x, int32_t y) {
    bool was_waiting = c->waiting;
    if (is_the_second(c, now_ms, x, y)) {
        c->waiting = false;
        return CLICKS_DOUBLE;
    }
    *c = (struct clicks){.waiting = true, .at_ms = now_ms, .x = x, .y = y};
    return was_waiting ? CLICKS_SINGLE_THEN_WAITS : CLICKS_WAITS;
}

bool clicks_single_due(struct clicks *c, int64_t now_ms) {
    if (!c->waiting || now_ms - c->at_ms < CLICKS_MS) {
        return false;
    }
    c->waiting = false;
    return true;
}
