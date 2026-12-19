/* pvr_ccb — the two rings of commands between the kernel and the GPU's
 * firmware (plan C5.1), in memory that both see. One writes, the other reads;
 * one slot stays empty, so that a full ring differs from an empty one. Pure.
 *
 * **What the firmware wrote is not trusted**: an offset is cut to the ring. */
#ifndef MINIKERN_DRIVERS_PVR_CCB_H
#define MINIKERN_DRIVERS_PVR_CCB_H

#include <stdbool.h>
#include <stdint.h>

#include "pvr_rogue_fwif.h"

struct pvr_ccb {
    volatile struct rogue_fwif_ccb_ctl *ctl;
    volatile uint32_t *commands;
    uint32_t count; /* slots, a power of two */
    uint32_t words; /* of a command */
};

/* An empty ring over memory of zeroes. */
void pvr_ccb_init(struct pvr_ccb *r, void *ctl, void *commands, uint32_t count, uint32_t command_bytes);

/* Commands that the other side has not taken yet. */
uint32_t pvr_ccb_waiting(const struct pvr_ccb *r);
bool pvr_ccb_full(const struct pvr_ccb *r);

/* The slot that the next command gets. */
uint32_t pvr_ccb_next(const struct pvr_ccb *r);

/* Writes a command, whole before the other side can see it. KERR_BUSY when
 * the ring is full. The other side still has to be told. */
int pvr_ccb_put(struct pvr_ccb *r, const void *command);

/* The oldest command, copied out; false when there is none. */
bool pvr_ccb_take(struct pvr_ccb *r, void *command);

#endif
