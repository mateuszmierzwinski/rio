/* pvr_regs — the GPU's control registers, and a record of every access.
 *
 * The record has the Linux oracle's form (patches/linux/7.3.9/0009,
 * refs/linux-oracle/regs), so tools/linux/reg_diff.py compares the two. It is
 * always on: the registers are touched to start the firmware and to ring its
 * bell, not on a path where a store of 24 bytes shows. Callers hold the
 * kernel lock. */
#ifndef MINIKERN_DRIVERS_PVR_REGS_H
#define MINIKERN_DRIVERS_PVR_REGS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

/* Maps the window. Nothing may be read before the GPU has power, clocks and
 * is out of reset (pvr_power.h): the bus would not answer. */
int pvr_regs_map(phys_t base, uint64_t size);

uint32_t pvr_read32(uint32_t reg);
uint64_t pvr_read64(uint32_t reg);
/* A write comes after everything written to memory before it. */
void pvr_write32(uint32_t reg, uint32_t value);
void pvr_write64(uint32_t reg, uint64_t value);

/* Until (register & mask) == want: KERR_OK, or KERR_TIMEDOUT. Spins, so for
 * microseconds only. The record has its last value. */
int pvr_poll32(uint32_t reg, uint32_t want, uint32_t mask, uint64_t limit_us);
int pvr_poll64(uint32_t reg, uint64_t want, uint64_t mask, uint64_t limit_us);

/* Line n of the record, from 0, as text with its newline; its length, 0 past
 * the end. Kept from the start; what comes after it is full is counted. */
uint32_t pvr_regs_line(uint32_t n, char *out, uint32_t room);
uint32_t pvr_regs_lost(void);
void pvr_regs_forget(void);

#endif
