/* pvr_fw — the GPU's firmware, from its image to running (plan C3.2, C4.2 to
 * C4.4): its memory, what it is told before it starts, and the start. As
 * pvr_fw.c and pvr_fw_mips.c of Linux 7.3.9, in the same order and at the same
 * addresses of the firmware's, so that both can be compared byte by byte. */
#ifndef MINIKERN_DRIVERS_PVR_FW_H
#define MINIKERN_DRIVERS_PVR_FW_H

#include <stdbool.h>
#include <stdint.h>

#include "drivers/pvr/pvr_fwheap.h"
#include "drivers/pvr/pvr_fwimage.h"
#include "kernel/dmamem.h"
#include "pvr_rogue_fwif.h"

/* Memory that the firmware and the kernel both see. */
struct pvr_fw_object {
    struct dma_mem mem;
    uint32_t page;    /* in the firmware's heap */
    uint32_t address; /* as the firmware sees it; 0: there is none */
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

struct pvr_fw {
    bool running;
    struct pvr_fwheap heap;
    struct dma_mem table; /* the heap's, 4 pages */
    struct pvr_fw_object part[PVR_FW_PARTS];
};

/* What the firmware must be told of the machine. */
struct pvr_fw_machine {
    const struct pvr_fwimage *image;
    const struct pvr_device *core;
    phys_t registers;
    uint32_t core_hz;
    void (*sleep_until)(uint64_t ns);
};

/* Builds all of it, starts the processor and waits until the firmware says
 * that it runs; may sleep. What fails is said. `pvr_fw_down` follows in every
 * case: after a failure the GPU may still be at work in this memory. */
int pvr_fw_boot(struct pvr_fw *fw, const struct pvr_fw_machine *m);

/* The GPU in reset, and the memory back. Once the firmware ran, only
 * switching the clocks off makes sure that the GPU writes no more:
 * `off` does that, between the two. */
void pvr_fw_down(struct pvr_fw *fw, void (*off)(void));

/* More memory for the firmware: zeroed, in its heap. */
int pvr_fw_object_make(struct pvr_fw *fw, const char *name, uint32_t bytes, struct pvr_fw_object *out);
void pvr_fw_object_free(struct pvr_fw *fw, struct pvr_fw_object *o);

/* A part's name, for the debugger. */
const char *pvr_fw_part_name(enum pvr_fw_part p);

#endif
