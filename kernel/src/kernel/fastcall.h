/* System calls answered without the kernel lock (plan K7.1).
 *
 * A call that only reads what cannot change under it needs no lock: the
 * time is the hart's own counter and three words read as one
 * (`wallclock_ns`), a thread's and a process's ids never change while the
 * thread runs, and a uid is one word. Waiting for the lock to read them
 * made the cheapest calls as slow as the longest hold, four thousand times
 * a second under Firefox.
 *
 * `fastcall_try` is what the trap handler asks before it takes the lock
 * (`trap_set_fast_call`). It answers `clock_gettime` of the clocks that are
 * the counter, `getpid`, `gettid`, `getuid`, `geteuid`, `getgid`,
 * `getegid`, and declines everything else and every case with more to it:
 * a process with a seccomp filter (the filter decides), a thread its
 * process's exit has ended or that has a signal to take (the usual way
 * deals with both), calls being traced, a result address that is unaligned
 * or not there (the usual way copies it, or reports the fault).
 *
 * `minikern.nofastcalls` is the control; `/proc/klock` counts.
 */
#ifndef MINIKERN_KERNEL_FASTCALL_H
#define MINIKERN_KERNEL_FASTCALL_H

#include <stdbool.h>

#include "arch/riscv/trap.h"

bool fastcall_try(struct trapframe *tf);

/* What a short call that slept and must be finished under the kernel lock still owes before the way
 * back (`trap_set_fast_finish`): an interrupted wait noted for its restart, as the long way notes it. */
void fastcall_finish(struct trapframe *tf);

void fastcall_enable(bool on);

/* Futex wakes answered here because nobody waited (K8.3): `/proc/futexes`. */
uint64_t fastcall_futex_wakes(void);
/* And waits answered here because the word had changed already. */
uint64_t fastcall_futex_waits(void);

#endif
