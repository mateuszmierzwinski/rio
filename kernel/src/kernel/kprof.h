/* kprof — cycles by kernel function, for a kernel built to count them (the
 * Firefox investigation, 2027-01-01: the sampler of kernel/pcsample.h is
 * blind inside the kernel, which runs with interrupts off).
 *
 * A kernel built with `-finstrument-functions` (tools: `bazel build
 * //kernel:minikern_board --per_file_copt='kernel/src/.*\.c$@-finstrument-functions'`;
 * never the installed kernel: every function pays for two calls) calls the
 * two hooks here at every function's entry and exit. While counting is on,
 * the cycles since the hart's last event are charged to where it was: the
 * function entered, or the place a finished function returned to. So each
 * address gathers its own cycles, without those of what it called.
 *
 *   echo 1 > /proc/kprof     count from zero
 *   echo 0 > /proc/kprof     stop, and gather the harts' tables into one
 *   echo p3 > /proc/kprof    the page the next read gives
 *   cat /proc/kprof          "address cycles events", 80 lines a page; a
 *                            script names the functions from the kernel's ELF
 *
 * In a kernel built the usual way nothing calls the hooks and the file says so. */
#ifndef MINIKERN_KERNEL_KPROF_H
#define MINIKERN_KERNEL_KPROF_H

#include <stdint.h>

uint32_t kprof_file(char *out, uint32_t room);
int32_t kprof_write(const char *text, uint32_t n);

#endif
