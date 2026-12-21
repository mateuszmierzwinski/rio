#include "kernel/kmstiming.h"

#include "arch/riscv/timer.h"
#include "lib/kfmt.h"

#define TOOK_SLOTS 4u   /* flips that waited 0, 1, 2, 3 or more vsyncs */
#define COMMIT_SLOTS 9u /* commits 0-2 ms after a vsync, 2-4, ... 16 and later */
#define COMMIT_SLOT_NS 2000000ull
#define LATE_NS 5000000ull /* a watcher's wake this late costs a frame */

/* A running average and worst, in ns. */
struct spread {
    uint64_t n, sum, max;
};

static struct {
    uint64_t took[TOOK_SLOTS];
    uint64_t commit_at[COMMIT_SLOTS];
    struct spread seen, read, next, fence, wake;
    uint64_t wakes_late;
    uint64_t event_queued_ns, flip_done_ns; /* 0: none outstanding */
} t;

static void add(struct spread *s, uint64_t ns) {
    s->n++;
    s->sum += ns;
    s->max = ns > s->max ? ns : s->max;
}

static unsigned long long avg_us(const struct spread *s) {
    return (unsigned long long)(s->n != 0u ? s->sum / s->n / 1000u : 0u);
}

static unsigned long long max_us(const struct spread *s) {
    return (unsigned long long)(s->max / 1000u);
}

void kmstiming_flip_taken(uint64_t waited, uint64_t seen_ns) {
    t.took[waited < TOOK_SLOTS ? waited : TOOK_SLOTS - 1u]++;
    add(&t.seen, seen_ns);
    t.flip_done_ns = timer_ns();
}

void kmstiming_event_queued(void) {
    t.event_queued_ns = timer_ns();
}

void kmstiming_event_read(void) {
    if (t.event_queued_ns != 0u) {
        add(&t.read, timer_ns() - t.event_queued_ns);
        t.event_queued_ns = 0;
    }
}

void kmstiming_commit(uint64_t after_vsync_ns) {
    if (after_vsync_ns != UINT64_MAX) {
        uint64_t slot = after_vsync_ns / COMMIT_SLOT_NS;
        t.commit_at[slot < COMMIT_SLOTS ? slot : COMMIT_SLOTS - 1u]++;
    }
    if (t.flip_done_ns != 0u) {
        add(&t.next, timer_ns() - t.flip_done_ns);
        t.flip_done_ns = 0;
    }
}

void kmstiming_in_fence(uint64_t ns) {
    add(&t.fence, ns);
}

void kmstiming_watcher_woke(uint64_t late_ns) {
    add(&t.wake, late_ns);
    t.wakes_late += late_ns > LATE_NS ? 1u : 0u;
}

uint32_t kmstiming_status(char *out, uint32_t room) {
    size_t n = kfmt_snprintf(
        out, room,
        "flips_by_vsyncs: %llu %llu %llu %llu\nflip_seen_us: avg %llu max %llu\n"
        "event_read_us: avg %llu max %llu\nflip_to_commit_us: avg %llu max %llu\n"
        "commit_ms_after_vsync: %llu %llu %llu %llu %llu %llu %llu %llu %llu\n"
        "in_fences: %llu, avg wait %llu us\nwatcher_late_us: avg %llu max %llu, over 5 ms %llu\n",
        (unsigned long long)t.took[0], (unsigned long long)t.took[1], (unsigned long long)t.took[2],
        (unsigned long long)t.took[3], avg_us(&t.seen), max_us(&t.seen), avg_us(&t.read), max_us(&t.read),
        avg_us(&t.next), max_us(&t.next), (unsigned long long)t.commit_at[0], (unsigned long long)t.commit_at[1],
        (unsigned long long)t.commit_at[2], (unsigned long long)t.commit_at[3], (unsigned long long)t.commit_at[4],
        (unsigned long long)t.commit_at[5], (unsigned long long)t.commit_at[6], (unsigned long long)t.commit_at[7],
        (unsigned long long)t.commit_at[8], (unsigned long long)t.fence.n, avg_us(&t.fence), avg_us(&t.wake),
        max_us(&t.wake), (unsigned long long)t.wakes_late);
    return n < room ? (uint32_t)n : room;
}
