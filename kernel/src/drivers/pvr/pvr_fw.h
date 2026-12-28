/* pvr_fw — the GPU's firmware, from its image to running (plan C3.2, C4.2 to
 * C4.4): its memory, what it is told before it starts, and the start. As
 * pvr_fw.c and pvr_fw_mips.c of Linux 7.3.9, in the same order and at the same
 * addresses of the firmware's, so that both can be compared byte by byte. */
#ifndef MINIKERN_DRIVERS_PVR_FW_H
#define MINIKERN_DRIVERS_PVR_FW_H

#include <stdbool.h>
#include <stdint.h>

#include "drivers/pvr/pvr_ccb.h"
#include "drivers/pvr/pvr_fwheap.h"
#include "drivers/pvr/pvr_fwimage.h"
#include "drivers/pvr/pvr_start.h"
#include "kernel/dmamem.h"
#include "pvr_rogue_fwif.h"

/* Memory that the firmware and the kernel both see. */
struct pvr_fw_object {
    struct dma_mem mem;
    uint32_t page;    /* in the firmware's heap */
    uint32_t address; /* as the firmware sees it; 0: there is none */
    /* Writes what the firmware must find in it, over zeroes: when it is made,
     * and again after a crash. NULL: zeroes. Must not sleep. */
    void (*fill)(void *cpu, void *self);
    void *self;
    struct pvr_fw_object *next; /* among those made by pvr_fw_object_make */
};

/* What every start needs. The order is Linux's. */
enum pvr_fw_part {
    PVR_FW_CODE,
    PVR_FW_DATA,
    PVR_FW_CONNECTION,
    PVR_FW_KCCB_CTL, /* the ring of commands to the firmware */
    PVR_FW_KCCB,
    PVR_FW_FWCCB_CTL, /* and from it */
    PVR_FW_FWCCB,
    PVR_FW_KCCB_ANSWERS,
    PVR_FW_POWER_SYNC,
    PVR_FW_HWRINFO, /* what it writes when the hardware hung */
    PVR_FW_MMUCACHE_SYNC,
    PVR_FW_SYSDATA,
    PVR_FW_FAULT_PAGE,
    PVR_FW_GPU_UTIL,
    PVR_FW_RUNTIME_CFG,
    PVR_FW_TRACE0,
    PVR_FW_TRACE1,
    PVR_FW_TRACE_CTL,
    PVR_FW_OSDATA,
    PVR_FW_OSINIT,
    PVR_FW_SYSINIT,
    PVR_FW_PARTS,
};

/* What the firmware must be told of the machine. */
struct pvr_fw_machine {
    const struct pvr_fwimage *image;
    const struct pvr_device *core;
    phys_t registers;
    uint32_t core_hz;
    void (*sleep_until)(uint64_t ns);
};

struct pvr_fw {
    struct pvr_fw_machine machine;
    struct pvr_fwheap heap;
    struct dma_mem table; /* the heap's, 4 pages */
    struct pvr_fw_object part[PVR_FW_PARTS];
    struct pvr_boot_places places;
    struct pvr_ccb to, from;  /* commands to the firmware, and from it */
    struct pvr_fw_object *objects; /* the others: not among the parts */
    uint32_t log_groups;      /* what it logs: ROGUE_FWIF_LOG_TYPE_GROUP_* */
};

/* Builds all of it in memory. What fails is said, and leaves nothing. The GPU
 * is not touched. */
int pvr_fw_make(struct pvr_fw *fw, const struct pvr_fw_machine *m);

/* As it was when it was made, but for its log: for a start after a crash. The
 * GPU must be off. */
int pvr_fw_make_again(struct pvr_fw *fw);

/* Starts the processor and waits until the firmware says that it runs; may
 * sleep. What fails is said, and the GPU may then still be at work in this
 * memory: halt it and switch it off. The same after `pvr_fw_make`, and after
 * a halt with the memory as the firmware left it. */
int pvr_fw_run(struct pvr_fw *fw);

/* Gives the memory back. The GPU must be off: until then it may write. */
void pvr_fw_free(struct pvr_fw *fw);

/* More memory for the firmware, in its heap. `out` stays where it is until it
 * is freed. Give `fill` and `self` in it, the rest zero. */
int pvr_fw_object_make(struct pvr_fw *fw, const char *name, uint32_t bytes, struct pvr_fw_object *out);
void pvr_fw_object_free(struct pvr_fw *fw, struct pvr_fw_object *o);

/* Where the kernel sees a part. */
void *pvr_fw_cpu(const struct pvr_fw *fw, enum pvr_fw_part p);

/* A part's name, for the debugger. */
const char *pvr_fw_part_name(enum pvr_fw_part p);

/* Flags for probing the firmware as a black box, as the published interface names them, from the
 * firmware's next start: `config` is OR-ed into the system's configuration flags (0, the default:
 * what the driver tells it by itself); pvr_fw_os_flags replaces the OS's configuration flags, which
 * by default switch contexts for transfer, geometry and fragment work (0 is Linux's way). */
void pvr_fw_probe_flags(uint32_t config);
void pvr_fw_os_flags(uint32_t os_config);

#endif
