#include "kernel/virtualvsync.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/vsync_book.h"
#include "kernel/sched.h"

#define LOOK_AGAIN_NS 250000000ull /* with a monitor showing: is the virtual output wanted yet? */

static struct virtualvsync_ports ports;
static bool quiet_now;
static uint64_t made;

/* Whether the next wake makes a vsync, and how long a frame is then. */
static uint64_t frame_wanted(void) {
    return quiet_now || !ports.wanted() ? 0u : ports.period_ns();
}

static void make_them(void *unused) {
    uint64_t last = 0;
    (void)unused;
    for (;;) {
        uint64_t period = frame_wanted(), now = timer_ns();
        if (period == 0u) {
            last = 0;
            (void)sched_sleep_until(now + LOOK_AGAIN_NS);
            continue;
        }
        last = vsync_book_next_virtual(last, now, period);
        (void)sched_sleep_until(last);
        if (frame_wanted() != 0u) { /* a monitor may have come in the sleep */
            ports.vsync(timer_ns());
            made++;
        }
    }
}

int virtualvsync_start(const struct virtualvsync_ports *given) {
    if (given == NULL || given->wanted == NULL || given->period_ns == NULL || given->vsync == NULL) {
        return KERR_INVAL;
    }
    ports = *given;
    return sched_start_kernel_thread("virtual_vsync", make_them, NULL, 0);
}

void virtualvsync_quiet(bool quiet) {
    quiet_now = quiet;
}

uint64_t virtualvsync_made(void) {
    return made;
}
