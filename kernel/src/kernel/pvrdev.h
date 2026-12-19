/* pvrdev — /dev/rio-gpu: the GPU switched on and off by hand, while its driver
 * grows (plan C1; with `minikern.pvr`).
 *
 * `echo 1 > /dev/rio-gpu` starts it, `echo 0` stops it. Reading gives its
 * state in one line, then every register access so far in the form of the
 * Linux oracle's record (drivers/pvr/pvr_regs.h). Not at boot: what hangs the
 * bus must not be able to keep the board from starting again. */
#ifndef MINIKERN_KERNEL_PVRDEV_H
#define MINIKERN_KERNEL_PVRDEV_H

#include "core/fdt.h"

/* Makes the node, and keeps the tree, whose blob stays. */
int pvrdev_install(const struct fdt *fdt);

#endif
