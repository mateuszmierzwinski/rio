/* pvr_gpu — the one GPU of this machine: a PowerVR BXE-4-32 MC1 on the
 * JH7110 (plan C1 to C5): on and off, asleep and awake, and back after a
 * crash. Follows pvr_device.c and pvr_power.c of drivers/gpu/drm/imagination
 * in Linux 7.3.9 in what it does and in which order. */
#ifndef MINIKERN_DRIVERS_PVR_GPU_H
#define MINIKERN_DRIVERS_PVR_GPU_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"
#include "drivers/pvr/pvr_cmd.h"
#include "drivers/pvr/pvr_fw.h"
#include "drivers/pvr/pvr_fwimage.h"

#define PVR_IRQ 82u /* the SoC's interrupt source */

/* Which core it is: branch, version, number of units, configuration, 16 bits
 * each from the top, as register CORE_ID__PBVNC has them. */
#define PVR_BVNC(b, v, n, c) \
    ((uint64_t)(b) << 48 | (uint64_t)(v) << 32 | (uint64_t)(n) << 16 | (uint64_t)(c))
#define PVR_BVNC_PART(bvnc, n) ((uint32_t)((bvnc) >> (48u - 16u * (n))) & 0xffffu) /* n: 0 is b */

struct pvr_gpu {
    bool up;     /* it said who it is, and its firmware is in memory */
    bool asleep; /* up, and without clocks: only the memory is kept */
    bool busy;   /* somebody changes one of these, and may sleep */
    uint64_t bvnc;
    struct pvr_fwimage firmware;
    struct pvr_device core; /* what it has and needs, as its firmware says */
    struct pvr_fw fw;
    struct pvr_cmd cmd;
    uint32_t users; /* address spaces, whose memory the firmware knows */
    uint64_t used_ns; /* when it was last given something to do */
    uint32_t resets, sleeps;
    uint32_t stalls;        /* looks at it in which nothing had moved */
    uint32_t seen_executed; /* commands done, at the last look */
};

/* What the driver needs of the kernel around it. */
struct pvr_ports {
    /* The whole of a file under the firmware directory, 8-byte aligned; kept
     * until `drop`. An error of the file system when it is not there. */
    int (*firmware)(const char *name, uint8_t **data, uint32_t *size);
    void (*drop)(uint8_t *data);
    /* The thread that calls sleeps until then, and others have the kernel lock. */
    void (*sleep_until)(uint64_t ns);
    struct pvr_cmd_ports cmd;
    /* Lets PVR_IRQ through, or not. It calls pvr_gpu_irq_is_ours, and in a
     * thread pvr_gpu_irq. */
    void (*irq)(bool on);
    /* The GPU was stopped in its work, and will never finish it. */
    void (*lost)(void);
    /* It runs again, or sleeps: who waited for that looks again. */
    void (*settled)(void);
    /* The GPU crashed: for the debugger, before it is started anew. NULL: go
     * on without. */
    void (*crashed)(const char *why);
    /* Between the steps of a start: whoever waits for the kernel lock has it
     * once (a start held it 60 ms; plan K4). NULL: nothing. */
    void (*let_others_in)(void);
};

/* Each of these may sleep, gives KERR_BUSY while another is at it, and says
 * what fails. */

/* Power, clocks, resets, the core's id, its firmware, started. KERR_OK too
 * when it is up already; KERR_NODEV for no GPU, or one this driver does not
 * know. What fails leaves it off. */
int pvr_gpu_start(const struct fdt *fdt, const struct pvr_ports *ports);

/* Off again; nothing when it is not up. KERR_BUSY too while it has users. */
int pvr_gpu_stop(void);

/* For jobs, without sleeping: whether a command can go now, and sends one. */
bool pvr_gpu_has_room(void);
void pvr_gpu_give(const struct rogue_fwif_kccb_cmd *cmd);

/* Any other command, and its answer (pvr_cmd_run): wakes the GPU first, and
 * waits while it is reset. */
int pvr_gpu_run(const struct rogue_fwif_kccb_cmd *cmd, uint32_t *answer);

/* The firmware lets go of one of its objects, before that is freed: a
 * ROGUE_FWIF_CLEANUP_* and where the object is. */
void pvr_gpu_clean_up(uint32_t type, uint32_t address);

/* For who keeps memory with the firmware: waits while the GPU is started or
 * reset, then counts. KERR_IO when it is not up. */
int pvr_gpu_get(void);
void pvr_gpu_put(void);

/* The GPU has forgotten all page tables when this comes back, if only because
 * it was off or had to be reset. */
void pvr_gpu_forget_tables(void);

/* Without clocks until `pvr_gpu_wake`, once its work is done. KERR_TIMEDOUT
 * when the firmware does not let go; it is started anew then. */
int pvr_gpu_sleep(void);
int pvr_gpu_wake(void);

/* Asleep, puts the firmware's memory back to what it was before it ever ran,
 * to be looked at; `pvr_gpu_wake` then starts it from its beginning.
 * KERR_INVAL when awake. */
int pvr_gpu_rewind(void);

/* Everything off and on, and the firmware from its beginning: after a crash.
 * When it does not come back, the GPU is asleep, and may be tried again. */
int pvr_gpu_reset(const char *why);

/* Twice a second: is the firmware alive? Starts it anew when not. */
void pvr_gpu_look_after(void);

bool pvr_gpu_irq_is_ours(void);
void pvr_gpu_irq(void);

struct pvr_gpu *pvr_gpu(void);

#endif
