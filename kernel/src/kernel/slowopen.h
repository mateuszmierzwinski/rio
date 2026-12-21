/* slowopen — which paths take long to open (plan E2.2).
 *
 * An open runs under the kernel lock, so a slow one delays every other hart's
 * work and every timed wake. `/proc/slowopens` gives, for each path that took
 * over 0.5 ms to open, how often, the total and the worst, in microseconds;
 * digits in a path are shown as N, so /proc/<pid>/... adds up as one. */
#ifndef MINIKERN_KERNEL_SLOWOPEN_H
#define MINIKERN_KERNEL_SLOWOPEN_H

#include <stdint.h>

/* One open of `path` that took `ns`. Under the kernel lock. */
void slowopen_note(const char *path, uint64_t ns);

/* Starts again: `echo 0 > /proc/slowopens` (root). */
void slowopen_forget(void);

/* The text of /proc/slowopens. */
uint32_t slowopen_file(char *out, uint32_t room);

#endif
