/* cpumap — CPU numbers as programs know them, and the harts behind them.
 *
 * A program's CPUs are 0..n-1. The kernel's hart table has a place for every
 * hart in the device tree, and not all of them run programs: on the JH7110
 * place 0 is the S7 monitor core. CPU n is the n-th hart that does, the same
 * count /proc/cpuinfo and /proc/stat print. Masks crossing the system-call
 * boundary go through here; a program that pinned itself to CPU 0 used to
 * wait for the monitor core for ever, and CPU 4 could not be named
 * (2026-12-19, plan B2.7).
 *
 * Pure, host-tested (cpumap_test). `present` is the harts that run programs,
 * one bit a place.
 */
#ifndef MINIKERN_CORE_CPUMAP_H
#define MINIKERN_CORE_CPUMAP_H

#include <stdint.h>

/* The harts a mask of CPU numbers names; a number past the last names none. */
uint64_t cpumap_harts_of(uint64_t cpus, uint64_t present);

/* The CPU numbers of a mask of harts; one that runs no programs has none. */
uint64_t cpumap_cpus_of(uint64_t harts, uint64_t present);

#endif
