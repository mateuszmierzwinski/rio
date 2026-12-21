/* freezetest — the freezer, cycled while the machine works (plan S1.3).
 *
 * `minikern.freezetest=<n>` freezes every program, waits until each thread is
 * frozen enough (`sched_first_unfrozen`), thaws, and does it again: n times,
 * one cycle every two beats of 100 ms, from `minikern.freezetestat=<s>`
 * seconds of uptime. A cycle whose freeze is not complete within 5 s is
 * counted stuck and the thread named. `/proc/freezer` says how it goes; the
 * Go gate, run meanwhile, says whether anything was lost. */
#ifndef MINIKERN_KERNEL_FREEZETEST_H
#define MINIKERN_KERNEL_FREEZETEST_H

#include <stdint.h>

/* Arms `cycles` cycles from `start_ns` of uptime. */
void freezetest_arm(uint32_t cycles, uint64_t start_ns);

/* One beat of the test: call every 100 ms. Nothing when not armed. */
void freezetest_beat(void);

/* `/proc/freezer`. */
uint32_t freezetest_file(char *out, uint32_t room);

#endif
