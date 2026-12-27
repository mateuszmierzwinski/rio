#include "core/vsync_book.h"

void vsync_book_init(struct vsync_book *b, uint64_t period_ns) {
    *b = (struct vsync_book){.period_ns = period_ns};
}

void vsync_book_restart(struct vsync_book *b) {
    b->last_ns = 0u;
    b->flip_waiting = false;
}

/* Periods in `gap`, to the nearest. */
static uint32_t periods_in(const struct vsync_book *b, uint64_t gap) {
    uint64_t n = b->period_ns == 0u ? 1u : (gap + b->period_ns / 2u) / b->period_ns;
    return n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
}

static void judge_the_gap(struct vsync_book *b, uint64_t now, uint64_t gap) {
    b->shortest_ns = b->shortest_ns == 0u || gap < b->shortest_ns ? gap : b->shortest_ns;
    b->longest_ns = gap > b->longest_ns ? gap : b->longest_ns;
    if (2u * gap > 3u * b->period_ns) {
        uint32_t n = periods_in(b, gap);
        b->lost += n > 1u ? n - 1u : 1u;
        b->first_lost_ns = b->first_lost_ns == 0u ? now : b->first_lost_ns;
        b->last_lost_ns = now;
    }
}

static void judge_the_flip(struct vsync_book *b, bool pending) {
    if (!b->flip_waiting) {
        return;
    }
    b->flip_waiting = false;
    if (pending) {
        b->late++;
    } else {
        b->taken++;
    }
}

uint32_t vsync_book_vsync(struct vsync_book *b, uint64_t now_ns, bool pending) {
    uint32_t periods = 0u;
    b->vsyncs++;
    judge_the_flip(b, pending);
    if (b->last_ns != 0u && now_ns > b->last_ns) {
        judge_the_gap(b, now_ns, now_ns - b->last_ns);
        periods = periods_in(b, now_ns - b->last_ns);
    }
    b->last_ns = now_ns;
    return periods;
}

uint64_t vsync_book_next_virtual(uint64_t last_ns, uint64_t now_ns, uint64_t period_ns) {
    uint64_t due = last_ns + period_ns;
    return last_ns == 0u || due <= now_ns ? now_ns + period_ns : due;
}

void vsync_book_flip(struct vsync_book *b) {
    b->flips++;
    b->flip_waiting = true;
}
