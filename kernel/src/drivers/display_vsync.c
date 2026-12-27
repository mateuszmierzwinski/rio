#include "drivers/display_vsync.h"

#include <stddef.h>

#include "arch/riscv/plic.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/dc8200.h"
#include "kernel/irq.h"

#define DC8200_VSYNC_SOURCE 95u
#define NS_PER_KHZ_PERIOD 1000000ull /* a pixel at 1 kHz lasts 10^6 ns */

/* A flip test. The handler flips while `left` is not 0, then goes home. */
struct flip_test {
    bool running;
    bool begun;        /* the book was started for it */
    uint64_t start_ns; /* the first flip is made at the first vsync after this */
    bool done;
    bool said;
    uint32_t left;
    uint32_t asked;
    uint32_t showing; /* 0: the frame, 1: the copy */
    phys_t pictures[2];
};

static struct vsync_book book;
static uint32_t served_by[SMP_MAX_HARTS]; /* vsyncs each hart took: is the routing used? */
static struct flip_test test;
static bool armed;
static bool held;

/* The next flip of a test, or the way home when it has made them all. */
static void flip_for_the_test(void) {
    if (test.left == 0u) {
        (void)dc8200_flip(test.pictures[0]);
        test.running = false;
        test.done = true;
        return;
    }
    test.left--;
    test.showing ^= 1u;
    if (dc8200_flip(test.pictures[test.showing]) == KERR_OK) {
        vsync_book_flip(&book);
    }
}

/* A test that waits for its start: the book begins anew at its first vsync,
 * so the report covers the test's frames alone. */
static bool the_test_flips_now(uint64_t now) {
    if (!__atomic_load_n(&test.running, __ATOMIC_ACQUIRE) || now < test.start_ns) {
        return false;
    }
    if (!test.begun) {
        test.begun = true;
        vsync_book_init(&book, book.period_ns);
    }
    return true;
}

/* Runs without the kernel lock (`irq_handler.lockless`): it touches the
 * controller, the book and the test, which nothing else writes while the
 * source is enabled (`display_vsync_hold` disables it first). */
static void on_vsync(void *self) {
    uint64_t now;
    (void)self;
    if (!dc8200_vsync_seen()) {
        return; /* shared line, or a vsync a poller already took */
    }
    now = timer_ns();
    if (smp_hart_index() < SMP_MAX_HARTS) {
        served_by[smp_hart_index()]++;
    }
    (void)vsync_book_vsync(&book, now, dc8200_commit_pending());
    if (the_test_flips_now(now)) {
        flip_for_the_test();
    }
}

int display_vsync_start(const struct display_timing *t) {
    static const struct irq_handler handler = {
        .handle = on_vsync, .name = "dc8200_vsync", .lockless = true};
    uint64_t pixels = (uint64_t)t->htotal * t->vtotal;
    int rc = KERR_OK;
    vsync_book_init(&book, pixels * NS_PER_KHZ_PERIOD / t->pixel_khz);
    if (!armed) {
        rc = irq_register(DC8200_VSYNC_SOURCE, &handler);
        armed = rc == KERR_OK;
    }
    if (armed) {
        held = false;
        dc8200_vsync_interrupt(true);
        plic_route_everywhere(DC8200_VSYNC_SOURCE, true);
    }
    return rc;
}

void display_vsync_hold(bool hold) {
    if (!armed || hold == held) {
        return;
    }
    held = hold;
    if (hold) {
        plic_route_everywhere(DC8200_VSYNC_SOURCE, false);
        vsync_book_restart(&book); /* a timer's vsyncs may follow: the gap before them is not a loss either */
        return;
    }
    vsync_book_restart(&book);
    dc8200_vsync_interrupt(true);
    plic_route_everywhere(DC8200_VSYNC_SOURCE, true);
}

void display_vsync_virtual(uint64_t now_ns) {
    if (armed && held) {
        (void)vsync_book_vsync(&book, now_ns, false);
    }
}

uint64_t display_vsync_period_ns(void) {
    return book.period_ns;
}

void display_vsync_note_flip(void) {
    __atomic_add_fetch(&book.flips, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&book.flip_waiting, true, __ATOMIC_RELEASE); /* the handler judges it */
}

void display_vsync_book(struct vsync_book *out) {
    *out = book;
}

int display_vsync_flip_test(phys_t fb, phys_t copy, uint32_t flips, uint64_t start_ns) {
    if (!armed || held) {
        return KERR_NODEV;
    }
    if (test.running) {
        return KERR_BUSY;
    }
    if ((fb >> 32) != 0 || (copy >> 32) != 0) {
        return KERR_RANGE;
    }
    test.start_ns = start_ns;
    test.begun = false;
    test.pictures[0] = fb;
    test.pictures[1] = copy;
    test.showing = 0u;
    test.asked = flips;
    test.said = false;
    test.done = false;
    test.left = flips;
    __atomic_store_n(&test.running, true, __ATOMIC_RELEASE); /* last: the handler reads it */
    return KERR_OK;
}

void display_vsync_report(void) {
    if (!test.done || test.said) {
        return;
    }
    test.said = true;
    kprintf("display: flip test: %u flips, %llu taken, %llu late, %llu vsyncs lost "
            "(first at %llu ms, last at %llu ms of uptime); gaps %llu to %llu us; "
            "the plane is back on %08x\n",
            test.asked, (unsigned long long)book.taken, (unsigned long long)book.late,
            (unsigned long long)book.lost, (unsigned long long)(book.first_lost_ns / 1000000u),
            (unsigned long long)(book.last_lost_ns / 1000000u),
            (unsigned long long)(book.shortest_ns / 1000u),
            (unsigned long long)(book.longest_ns / 1000u), dc8200_fb_address());
    kprintf("display: vsyncs served by hart index 0..4: %u %u %u %u %u\n", served_by[0],
            served_by[1], served_by[2], served_by[3], served_by[4]);
}
