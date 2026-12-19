/* pvr_start — the register sequences that take the GPU's firmware processor
 * out of reset and back (plan C4.2, C4.4), as pvr_fw_startstop.c and
 * pvr_fw_mips.c of Linux 7.3.9 with patches/linux/7.3.9/0008 do it for this
 * core. refs/linux-oracle/regs/probe.log is what it must look like. */
#ifndef MINIKERN_DRIVERS_PVR_START_H
#define MINIKERN_DRIVERS_PVR_START_H

#include <stdint.h>

#include "core/types.h"
#include "pvr_device.h"

/* Where the processor finds what it needs before it has page tables. */
struct pvr_boot_places {
    phys_t boot_code, boot_data, exceptions;
};

/* KERR_NOTSUP for a core that this sequence is not for; KERR_TIMEDOUT when the
 * GPU's inner power does not come, with all of it in reset again. */
int pvr_start(const struct pvr_device *core, const struct pvr_boot_places *at);

/* Waits until nothing in the GPU is at work, and puts it into reset.
 * KERR_TIMEDOUT when something is, and it goes into reset all the same. */
int pvr_halt(void);

/* The firmware's interrupt. Only while the GPU has power. */
uint32_t pvr_irq_pending(void);
void pvr_irq_clear(void);

#endif
