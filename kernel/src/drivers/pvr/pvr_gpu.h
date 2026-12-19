/* pvr_gpu — the one GPU of this machine: a PowerVR BXE-4-32 MC1 on the
 * JH7110 (plan C1, C2). Follows drivers/gpu/drm/imagination/pvr_device.c of
 * Linux 7.3.9 in what it does and in which order. */
#ifndef MINIKERN_DRIVERS_PVR_GPU_H
#define MINIKERN_DRIVERS_PVR_GPU_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"
#include "drivers/pvr/pvr_fw.h"
#include "drivers/pvr/pvr_fwimage.h"

/* Which core it is: branch, version, number of units, configuration, 16 bits
 * each from the top, as register CORE_ID__PBVNC has them. */
#define PVR_BVNC(b, v, n, c) \
    ((uint64_t)(b) << 48 | (uint64_t)(v) << 32 | (uint64_t)(n) << 16 | (uint64_t)(c))
#define PVR_BVNC_PART(bvnc, n) ((uint32_t)((bvnc) >> (48u - 16u * (n))) & 0xffffu) /* n: 0 is b */

struct pvr_gpu {
    bool up;   /* it has power, said who it is, and its firmware runs */
    bool busy; /* somebody is at it, and may sleep */
    uint64_t bvnc;
    struct pvr_fwimage firmware;
    struct pvr_device core; /* what it has and needs, as its firmware says */
    struct pvr_fw fw;
};

/* What the driver needs of the kernel around it. */
struct pvr_ports {
    /* The whole of a file under the firmware directory, 8-byte aligned; kept
     * until `drop`. An error of the file system when it is not there. */
    int (*firmware)(const char *name, uint8_t **data, uint32_t *size);
    void (*drop)(uint8_t *data);
    /* The thread that calls sleeps until then, and others have the kernel lock. */
    void (*sleep_until)(uint64_t ns);
};

/* Power, clocks, resets, the core's id, its firmware, started. May sleep.
 * KERR_OK too when it is up already; KERR_BUSY while another is at it;
 * KERR_NODEV for no GPU, or one this driver does not know. What fails is said,
 * and leaves it off. */
int pvr_gpu_start(const struct fdt *fdt, const struct pvr_ports *ports);

/* Off again; nothing when it is not up. KERR_BUSY as above. */
int pvr_gpu_stop(void);

const struct pvr_gpu *pvr_gpu(void);

#endif
