/* areas — the kernel side of core/area.h (plan K2, docs/kernel/areas.md):
 * real frames, the pool for contiguous areas, the cache flush, and what can be
 * seen: `/proc/meminfo`, and the debugger's `areas` and `area <id>`.
 *
 * Drivers call core/area.h itself. */
#ifndef MINIKERN_KERNEL_AREAS_H
#define MINIKERN_KERNEL_AREAS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/area.h"
#include "core/fdt.h"

#define AREAS_POOL_MIB 128u     /* the default (Matt 2026-12-26: a 1080p film in the video unit takes 56 MiB of
                                * it); `minikern.contig=<MiB>` in the firmware's bootargs, 0 for none. The
                                * pool is taken before `/boot/cmdline.txt` is read: the option there is too late */
#define AREAS_POOL_MIB_MAX 1024u

/* Sets the pool aside and makes areas work. Right after the memory map, while
 * there is still a run that long. A pool that cannot be had is said, and
 * contiguous areas then look for a run like anybody else. */
void areas_start(uint32_t pool_mib);

/* Finds the cache controller: from then on an uncached area is one. */
void areas_find_the_cache(const struct fdt *fdt);

/* Whether AREA_UNCACHED gives memory past the caches. On a machine without
 * the alias (QEMU) devices see the caches, and it gives ordinary memory. */
bool areas_uncached_is_real(void);

/* Where the kernel sees all of an area, for as long as the area lives: the
 * same address each time. KERR_INVAL for NO_LOCK; KERR_NOMEM when the window
 * for such mappings is full. */
int area_map_kernel(struct area *a, void **at);

struct areas_pool {
    uint32_t pages;
    uint32_t free;
    uint32_t elsewhere; /* contiguous areas that the pool had no room for */
};
struct areas_pool areas_pool(void);

/* The debugger's commands. */
void areas_install_commands(void);

#endif
