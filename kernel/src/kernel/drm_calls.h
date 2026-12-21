/* drm_calls — what each DRM request costs (plan E2.2).
 *
 * `/proc/drmcalls` gives, for every request number a program used since the
 * boot, how often it ran and its average and worst time in microseconds:
 *
 *   0x45 vm_map: 1203 calls, avg 41 us, max 310 us
 *
 * Read it before and after a run to see what the run cost. Always on: two
 * clock reads a request. */
#ifndef MINIKERN_KERNEL_DRM_CALLS_H
#define MINIKERN_KERNEL_DRM_CALLS_H

#include <stdint.h>

/* Makes /proc/drmcalls. */
int drm_calls_install(void);

/* Counts one request of number `nr` that took `ns`. */
void drm_calls_count(uint32_t nr, uint64_t ns);

#endif
