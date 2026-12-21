#include "kernel/freezetest.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "kernel/sched.h"
#include "lib/kfmt.h"

#define STUCK_NS 5000000000ull /* a freeze not complete in 5 s is stuck */

static struct {
    uint32_t asked;
    uint32_t done;
    uint32_t stuck;
    uint64_t start_ns;
    uint64_t since_ns;  /* when the freeze now in progress was asked */
    uint64_t worst_ns;  /* the longest any freeze took to complete */
    uint64_t last_stuck_tid;
    bool freezing;
    bool said;
} test;

void freezetest_arm(uint32_t cycles, uint64_t start_ns) {
    test.asked = cycles;
    test.start_ns = start_ns;
}

static void report_once(void) {
    if (test.said) {
        return;
    }
    test.said = true;
    kprintf("freezer: test: %u of %u cycles complete, %u stuck; the slowest freeze took %llu us\n",
            test.done, test.asked, test.stuck, (unsigned long long)(test.worst_ns / 1000u));
}

/* The freeze in progress: complete, stuck, or still on its way. */
static void judge_the_freeze(uint64_t now) {
    uint64_t tid = sched_first_unfrozen();
    if (tid != 0u && now - test.since_ns < STUCK_NS) {
        return;
    }
    if (tid != 0u) {
        test.stuck++;
        test.last_stuck_tid = tid;
        kprintf("freezer: test: thread %llu not frozen after 5 s\n", (unsigned long long)tid);
    } else {
        test.worst_ns = now - test.since_ns > test.worst_ns ? now - test.since_ns : test.worst_ns;
        test.done++;
    }
    sched_thaw_all();
    test.freezing = false;
}

void freezetest_beat(void) {
    uint64_t now = timer_ns();
    if (test.asked == 0u || now < test.start_ns) {
        return;
    }
    if (test.freezing) {
        judge_the_freeze(now);
        return;
    }
    if (test.done + test.stuck >= test.asked) {
        report_once();
        return;
    }
    sched_freeze_all();
    test.since_ns = now;
    test.freezing = true;
}

uint32_t freezetest_file(char *out, uint32_t room) {
    uint64_t freezes = 0, thaws = 0;
    size_t n;
    sched_freezer_counts(&freezes, &thaws);
    n = kfmt_snprintf(out, room,
                      "freezes: %llu\nthaws: %llu\nfrozen_now: %s\ntest_asked: %u\ntest_done: %u\n"
                      "test_stuck: %u\ntest_slowest_us: %llu\ntest_last_stuck_tid: %llu\n",
                      (unsigned long long)freezes, (unsigned long long)thaws, test.freezing ? "yes" : "no",
                      test.asked, test.done, test.stuck, (unsigned long long)(test.worst_ns / 1000u),
                      (unsigned long long)test.last_stuck_tid);
    return n < room ? (uint32_t)n : (room == 0u ? 0u : room - 1u);
}
