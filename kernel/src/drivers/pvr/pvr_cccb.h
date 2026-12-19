/* pvr_cccb — the ring in which one queue of a context gives the firmware its
 * jobs (plan C8.1): bytes, not slots; each command has a header, and one that
 * would not fit before the end begins anew behind a padding command. As
 * pvr_cccb.c of Linux 7.3.9. Pure; what the firmware writes is not trusted. */
#ifndef MINIKERN_DRIVERS_PVR_CCCB_H
#define MINIKERN_DRIVERS_PVR_CCCB_H

#include <stdbool.h>
#include <stdint.h>

#include "pvr_rogue_fwif.h"

#define PVR_CCCB_BYTES 32768u /* every queue's, as in Linux */

struct pvr_cccb {
    volatile struct rogue_fwif_cccb_ctl *ctl;
    volatile uint8_t *ring;
    uint32_t bytes; /* a power of two */
    uint32_t write; /* what a kick tells the firmware; ctl's copy is the firmware's to set */
};

/* An empty ring over memory of zeroes; also after the firmware crashed. */
void pvr_cccb_init(struct pvr_cccb *r, void *ctl, void *ring, uint32_t bytes);

/* What a command takes with its header. */
uint32_t pvr_cccb_command(uint32_t bytes);

/* Whether commands of that many bytes together can ever fit, whatever is in
 * the ring; and whether they do now. */
bool pvr_cccb_can_fit(const struct pvr_cccb *r, uint32_t bytes);
bool pvr_cccb_fits(const struct pvr_cccb *r, uint32_t bytes);

/* Writes one, for which there is room. The firmware sees it once it is told of
 * `write`. `job`: what it names when it reports a crash. */
void pvr_cccb_put(struct pvr_cccb *r, uint32_t type, const void *data, uint32_t bytes, uint32_t job);

#endif
