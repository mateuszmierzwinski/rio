#include "kernel/displaypause.h"

#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "core/proclabels.h"
#include "kernel/labels.h"
#include "kernel/procfs.h"
#include "kernel/sched.h"
#include "kernel/signal.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

/* The processes paused now; at most every process there is. */
static struct {
    bool away;
    uint32_t n;
    uint32_t pids[PROC_MAX];
    uint64_t pauses;
    uint64_t resumes;
} paused;

static int (*pretend_port)(bool present);

void displaypause_set_pretend(int (*pretend)(bool present)) {
    pretend_port = pretend;
}

/* uspace_for_each_live's callback: pauses p when it is on the display. */
static void pause_if_on_the_display(struct uproc *p, uint32_t unused) {
    (void)unused;
    if (paused.n < PROC_MAX && proclabels_pause_on_unplug(labels_of(p)) && sched_freeze_process(p->pid) != 0u) {
        paused.pids[paused.n++] = p->pid;
    }
}

static void pause_the_display_programs(void) {
    paused.away = true;
    paused.n = 0;
    (void)uspace_for_each_live(pause_if_on_the_display, 0u);
    paused.pauses++;
    kprintf("display: %u program(s) on the display paused\n", paused.n);
}

/* Each let go and asked to redraw. A pid that ended meanwhile is skipped;
 * one reused since gets a SIGWINCH it ignores by default. */
static void resume_the_display_programs(void) {
    uint32_t resumed = 0;
    for (uint32_t i = 0; i < paused.n; i++) {
        if (uspace_by_pid(paused.pids[i]) == NULL) {
            continue;
        }
        (void)sched_thaw_process(paused.pids[i]);
        (void)sched_raise_on_process(paused.pids[i], SIGWINCH, SIGNAL_FROM_KERNEL);
        resumed++;
    }
    paused.away = false;
    paused.n = 0;
    paused.resumes++;
    kprintf("display: %u program(s) resumed and told to redraw\n", resumed);
}

void displaypause_monitor(bool present) {
    if (!present && !paused.away) {
        pause_the_display_programs();
    } else if (present && paused.away) {
        resume_the_display_programs();
    }
}

int32_t displaypause_write(const char *text, uint32_t n) {
    bool present = procfs_written_word(text, n, "plug");
    int rc;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (!present && !procfs_written_word(text, n, "unplug")) {
        return KERR_INVAL;
    }
    rc = pretend_port != NULL ? pretend_port(present) : KERR_NODEV;
    return rc == KERR_OK ? (int32_t)n : rc;
}

uint32_t displaypause_status(char *out, uint32_t room) {
    size_t at = kfmt_snprintf(out, room, "paused: %s\npauses: %llu\nresumes: %llu\npids:", paused.away ? "yes" : "no",
                              (unsigned long long)paused.pauses, (unsigned long long)paused.resumes);
    for (uint32_t i = 0; i < paused.n && at < room; i++) {
        at += kfmt_snprintf(out + at, room - at, " %u", paused.pids[i]);
    }
    if (at < room) {
        at += kfmt_snprintf(out + at, room - at, "\n");
    }
    return at < room ? (uint32_t)at : room;
}
