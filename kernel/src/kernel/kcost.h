/* kcost — cycles of named stretches of kernel code, on the ordinary kernel
 * (the file-operations investigation, 2027-01-01: the counting kernel of
 * kprof.h overstates whatever calls many small functions).
 *
 *   rc = KCOST(KCOST_UNLINK_XFS, xfs_unlink(vol, ...));
 *
 * adds the expression's cycles and one to the stretch's count. `/proc/kcost`
 * prints every stretch that ran: "name count cycles_each"; any write to it
 * starts the counts again. Loosely counted: no lock, no atomics. A stretch
 * that sleeps counts its sleep. */
#ifndef MINIKERN_KERNEL_KCOST_H
#define MINIKERN_KERNEL_KCOST_H

#include <stdint.h>

enum kcost {
    KCOST_OPENW_MAY_WRITE,
    KCOST_OPENW_FORGET_CACHED,
    KCOST_OPENW_CREATE,
    KCOST_OPENW_TRUNCATE,
    KCOST_OPENW_MODE,
    KCOST_OPENW_PAGES,
    KCOST_UNLINK_TELL_CACHE,
    KCOST_UNLINK_ABOUT_TO_CHANGE,
    KCOST_UNLINK_ENTER,
    KCOST_UNLINK_LOOKUP,
    KCOST_UNLINK_XFS,
    KCOST_UNLINK_SETTLE,
    KCOST_UNLINK_LEAVE,
    KCOST_WRITE_ENTER,
    KCOST_WRITE_LOOKUP,
    KCOST_WRITE_XFS,
    KCOST_WRITE_LEAVE,
    KCOST_TXN_SEAL,
    KCOST_TXN_LOG,
    KCOST_TXN_PUT,
    KCOST_CHECKPOINT,
    KCOST_SPARE_A,
    KCOST_SPARE_B,
    KCOST_SPARE_C,
    KCOST_UNLINKAT_PATH,
    KCOST_UNLINKAT_KIND,
    KCOST_UNLINKAT_PERM,
    KCOST_UNLINKAT_WRITERS,
    KCOST_OPENAT_REOPENED,
    KCOST_OPENAT_PATH,
    KCOST_OPENAT_OPEN,
    KCOST_OPENAT_AFTER,
    KCOST_OPENAT_PLAIN,
    KCOST_CLOSE,
    KCOST_FILES_DONE,
    KCOST_RELEASE_PAGES,
    KCOST_RELEASE_FORGET,
    KCOST_FAULT_FREE,
    KCOST_FAULT_FILE,
    KCOST_FAULT_LOCKED,
    KCOST_PREAD,
    KCOST_PREAD_PAGES,
    KCOST_PREAD_READY,
    KCOST_PREAD_CACHE,
    KCOST_PREAD_OUT,
    KCOST_OPENAT_WHOLE,
    KCOST_OPENAT_TAIL,
    KCOST_UNLINKAT_WHOLE,
    KCOST_UNLINK_OBJECT,
    KCOST_STAT_PATH,
    KCOST_STAT_IDENTITY,
    KCOST_STAT_PROCFS,
    KCOST_STAT_WHOLE,
    KCOST_STAT_NUMBER,
    KCOST_STAT_PUT,
    KCOST_COUNT
};

extern uint64_t kcost_cycles[KCOST_COUNT], kcost_times[KCOST_COUNT];

/* **The clock, not a hart's cycle counter** (2027-01-02): a stretch that ended on another hart than it began
 * on was the difference of two unrelated counters, usually huge and left out, sometimes not, and the
 * averages could not be trusted. 40 cycles a reading. The figures are nanoseconds. */
uint64_t timer_ns(void);

/* **Off until asked for** (2027-01-02): two clock readings a stretch were 80 cycles on every system call
 * (the files a call used given back) and 240 on a page read. `echo 1 > /proc/kcost` counts from zero,
 * `echo off` stops; off, a stretch is one load and a branch. */
extern uint8_t kcost_on;

static inline uint64_t kcost_now(void) {
    return kcost_on ? timer_ns() : 0u;
}

/* A stretch of two seconds or more is a wait, not work: left out. */
static inline void kcost_add(uint32_t which, uint64_t cycles) {
    if (kcost_on && cycles < (1ull << 31)) {
        kcost_cycles[which] += cycles;
        kcost_times[which]++;
    }
}

#define KCOST(which, expression)                                  \
    __extension__({                                               \
        uint64_t kcost_from_ = kcost_now();                       \
        __typeof__(expression) kcost_value_ = (expression);       \
        kcost_add(which, kcost_now() - kcost_from_);              \
        kcost_value_;                                             \
    })

#define KCOST_VOID(which, statement)                              \
    do {                                                          \
        uint64_t kcost_from_ = kcost_now();                       \
        statement;                                                \
        kcost_add(which, kcost_now() - kcost_from_);              \
    } while (0)

uint32_t kcost_file(char *out, uint32_t room);
int32_t kcost_write(const char *text, uint32_t n);

#endif
