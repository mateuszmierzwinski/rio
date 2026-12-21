/* pvrdev — the GPU's driver in this kernel, and its switch (plan C1, C5; with
 * `minikern.pvr`): the interrupt, the watcher, the files it reads, and two
 * nodes for who works on it.
 *
 * `/dev/rio-gpu` takes a word: `1` and `0` (on and off), `sleep`, `wake`,
 * `reset`, `ping` (a command to the firmware and its answer), `log <hex>` (what the
 * firmware logs: ROGUE_FWIF_LOG_TYPE_GROUP_*, 80007ffe for all), and three for
 * the tests: `hang` stops the firmware's processor, `assert` leaves what a
 * firmware that stopped itself leaves, and `confuse` sends it a command that
 * there is not. Reading gives its state in
 * one line, then every register access since `1`, in the form of the Linux
 * oracle's record (drivers/pvr/pvr_regs.h). `/dev/rio-gpu-log` is the
 * firmware's log, as Linux's debugfs prints it. `/dev/rio-gpu-memory` is what
 * the firmware is told before it starts, in the form of patch 0010 of the
 * oracle: after `sleep` and `rewind`.
 *
 * Not at boot, but for the first program that opens the GPU: what hangs the bus must not keep the board from starting. */
#ifndef MINIKERN_KERNEL_PVRDEV_H
#define MINIKERN_KERNEL_PVRDEV_H

#include <stdbool.h>

#include "core/fdt.h"

/* Makes the nodes, and keeps the tree, whose blob stays. `debug`: a crash of
 * the GPU enters KDL before it is started anew, and so does the first address
 * that it uses and may not. It stops the machine until somebody goes on. */
int pvrdev_install(const struct fdt *fdt, bool debug);

/* Somebody opened the GPU: switches it on if it is off. What fails is said, and
 * the requests then say KERR_IO. */
void pvrdev_wanted(void);

/* The GPU quiet for a hibernation (S1.9): switched off when nobody has it
 * open; with clients, their jobs in flight are let end (5 s at most, else
 * KERR_BUSY) and it is put to sleep, its firmware's memory kept, so that a
 * restored kernel wakes it on the next job as after any sleep. */
int pvrdev_release(void);

#endif
