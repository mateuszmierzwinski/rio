/* The JH7110's video unit: a Chips&Media WAVE511 decoder (H.264 and H.265).
 *
 * Written from what the hardware expects, read out of StarFive's device tree
 * (`vpu_dec@130A0000`: its power domain, clocks and resets) and of Linux's
 * `wave5` driver (the register map and the order of things); none of their
 * code is here (Matt, 2026-12-26). The unit's firmware is Chips&Media's,
 * read from `/lib/firmware/wave511/` and never in this repository.
 *
 * **Not switched on at boot**: what hangs the bus must not keep the board
 * from starting. `/proc/vpu` (kernel/vpudev.h) switches it on. */
#ifndef MINIKERN_DRIVERS_VPU_JH7110_H
#define MINIKERN_DRIVERS_VPU_JH7110_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"

/* The product code a WAVE511 answers in its product-number register. */
#define VPU_WAVE511_CODE 0x5110u

/* What the unit said when last asked. */
struct vpu_identity {
    bool on;               /* powered, clocked and out of reset */
    int rc;                /* why not, when not */
    uint32_t product_name; /* four letters, as a word */
    uint32_t product_code;
    uint32_t vcpu_status, busy;
};

/* Remembers the tree for the switch-on. Once, from the composition root. */
void vpu_jh7110_install(const struct fdt *fdt);

/* Power domain on, the five clocks running, the five resets released, the
 * registers mapped. KERR_OK when it already was; the step that failed says
 * so on the console. */
int vpu_jh7110_on(void);

/* The wait `vpu_jh7110_on` uses while the power domain settles: one that
 * sleeps, from the kernel, in place of the spin a driver alone can do. */
void vpu_jh7110_set_wait(void (*sleep_until)(uint64_t ns));

/* The unit's registers, by byte offset. 0 and ignored while it is off. */
uint32_t vpu_jh7110_read(uint32_t offset);
void vpu_jh7110_write(uint32_t offset, uint32_t value);

void vpu_jh7110_identity(struct vpu_identity *id);

/* The identity as text, for `/proc/vpu`. */
uint32_t vpu_jh7110_status(char *out, uint32_t room);

#endif
