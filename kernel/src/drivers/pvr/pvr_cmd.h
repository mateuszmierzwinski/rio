/* pvr_cmd — commands to the GPU's firmware and their answers, and what the
 * firmware says of itself (plan C5.1, C5.3). Callers hold the kernel lock;
 * what waits sleeps. */
#ifndef MINIKERN_DRIVERS_PVR_CMD_H
#define MINIKERN_DRIVERS_PVR_CMD_H

#include <stdbool.h>
#include <stdint.h>

#include "drivers/pvr/pvr_fw.h"

#define PVR_CMD_LIMIT_NS 1000000000ull /* Linux's, for each */

struct pvr_cmd_ports {
    /* Sleeps until somebody wakes `chan`, or the deadline, **or a signal
     * comes, which it does not tell apart**: who waits looks at the clock. */
    int (*wait)(const void *chan, uint64_t deadline_ns);
    void (*wake)(const void *chan);
    /* +1 and -1 around what must be finished: a thread that is killed while it
     * sleeps in between goes on until then (sched_hold). */
    void (*hold)(int32_t delta);
    /* The firmware asks for pages, or tells of a job that it ended. Must not
     * sleep. */
    void (*asked)(const struct rogue_fwif_fwccb_cmd *cmd);
};

struct pvr_cmd {
    struct pvr_fw *fw;
    const struct pvr_cmd_ports *ports;
    bool open;      /* the firmware runs and listens */
    uint32_t epoch; /* counts the closings: what waits across one is lost */
    uint64_t sent, interrupts, from_firmware;
    uint64_t missed;     /* answers that were there without an interrupt */
    bool restart_wanted; /* the firmware asked to be started anew */
};

void pvr_cmd_open(struct pvr_cmd *c, struct pvr_fw *fw, const struct pvr_cmd_ports *ports);

/* No more commands; whoever waits for an answer is told KERR_IO. */
void pvr_cmd_close(struct pvr_cmd *c);

/* Sends one and does not wait for its answer; waits for a free slot, up to the
 * limit (KERR_BUSY). KERR_IO when nobody listens. */
int pvr_cmd_send(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd, uint32_t *slot);

/* Sends one if there is room, without waiting for anything. */
bool pvr_cmd_has_room(const struct pvr_cmd *c);
void pvr_cmd_give(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd, uint32_t *slot);

/* Sends one and waits until the firmware has done it: its answer's bits
 * (ROGUE_FWIF_KCCB_RTN_SLOT_*) in `*answer`, which may be NULL.
 * KERR_TIMEDOUT when it never does. */
int pvr_cmd_run(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd, uint32_t *answer);

/* After the GPU's interrupt, in a thread: reads what the firmware sent and
 * wakes who waits. */
void pvr_cmd_interrupt(struct pvr_cmd *c);

/* The GPU forgets all that it has read of page tables: after one changed, and
 * before its memory is used for something else. Also the way to ask whether
 * the firmware answers (a HEALTH_CHECK it takes without a word). */
int pvr_cmd_forget_tables(struct pvr_cmd *c);

/* What it logs from now on; 0 for nothing. */
int pvr_cmd_log(struct pvr_cmd *c, uint32_t groups);

/* The firmware finishes its work and lets go of the hardware, which may be
 * switched off afterwards. */
int pvr_cmd_quiesce(struct pvr_cmd *c);

#endif
