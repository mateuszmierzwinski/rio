/* aliastest — how this machine's uncached alias of memory behaves (plan K2.3,
 * docs/kernel/areas.md 1.3): measured, as uncached areas rest on it.
 *
 * On the JH7110 all of RAM is there a second time, 0x4_0000_0000 higher, past
 * the caches. Reading /proc/uncached_alias runs the checks on a buffer of its
 * own and says what was seen, a line each. The CPU plays the device: through
 * the alias it reaches memory as the GPU does. */
#ifndef MINIKERN_KERNEL_ALIASTEST_H
#define MINIKERN_KERNEL_ALIASTEST_H

#include "core/fdt.h"

/* Makes the file, where there is such an alias and the cache controller to go
 * with it; KERR_NOENT elsewhere (QEMU). */
int aliastest_install(const struct fdt *fdt);

#endif
