/* pvr_gpu — see pvr_gpu.h. */
#include "drivers/pvr/pvr_gpu.h"

#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "drivers/pvr/pvr_power.h"
#include "drivers/pvr/pvr_regs.h"
#include "lib/kfmt.h"
#include "pvr_rogue_cr_defs.h"

/* The SoC's memory map: the tree that the board's firmware passes has no node
 * for the GPU (docs/gpu/jh7110-gpu-hw.md). */
#define GPU_BASE 0x18000000ull
#define GPU_BYTES 0x100000ull

/* This driver is written for one core, and tells no other what to do. */
#define THE_CORE PVR_BVNC(36, 50, 54, 182)

static struct pvr_gpu gpu;
static struct pvr_ports around;

static int who_is_it(void) {
    gpu.bvnc = pvr_read64(ROGUE_CR_CORE_ID__PBVNC);
    kprintf("pvr: core %u.%u.%u.%u%s\n", PVR_BVNC_PART(gpu.bvnc, 0), PVR_BVNC_PART(gpu.bvnc, 1),
            PVR_BVNC_PART(gpu.bvnc, 2), PVR_BVNC_PART(gpu.bvnc, 3),
            gpu.bvnc == THE_CORE ? "" : ", which this driver does not know");
    return gpu.bvnc == THE_CORE ? KERR_OK : KERR_NODEV;
}

/* By the name Linux gives it. */
static int load_the_firmware(void) {
    char name[64];
    const char *why = "there is no such file";
    uint8_t *data = NULL;
    uint32_t size = 0;
    int rc;
    (void)kfmt_snprintf(name, sizeof name, "powervr/rogue_%u.%u.%u.%u_v1.fw", PVR_BVNC_PART(gpu.bvnc, 0),
                        PVR_BVNC_PART(gpu.bvnc, 1), PVR_BVNC_PART(gpu.bvnc, 2), PVR_BVNC_PART(gpu.bvnc, 3));
    rc = around.firmware(name, &data, &size);
    if (rc == KERR_OK) {
        rc = pvr_fwimage_open(&gpu.firmware, data, size, gpu.bvnc, &gpu.core, &why);
    }
    if (rc != KERR_OK) {
        kprintf("pvr: firmware %s: %s (rc %d)\n", name, why, rc);
        around.drop(data);
        gpu.firmware = (struct pvr_fwimage){0};
        return rc;
    }
    kprintf("pvr: firmware %s: version %u.%u build %u, %u bytes\n", name,
            gpu.firmware.header->fw_version_major, gpu.firmware.header->fw_version_minor,
            gpu.firmware.header->fw_version_build, size);
    return KERR_OK;
}

static int bring_up(void) {
    int rc = pvr_regs_map(GPU_BASE, GPU_BYTES);
    rc = rc != KERR_OK ? rc : who_is_it();
    return rc != KERR_OK ? rc : load_the_firmware();
}

int pvr_gpu_start(const struct fdt *fdt, const struct pvr_ports *ports) {
    int rc;
    if (gpu.up) {
        return KERR_OK;
    }
    around = *ports;
    rc = pvr_power_on(fdt);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = bring_up();
    if (rc != KERR_OK) {
        pvr_power_off();
        return rc;
    }
    gpu.up = true;
    return KERR_OK;
}

void pvr_gpu_stop(void) {
    if (!gpu.up) {
        return;
    }
    gpu.up = false;
    pvr_power_off();
    around.drop((uint8_t *)(uintptr_t)gpu.firmware.data);
    gpu.firmware = (struct pvr_fwimage){0};
}

const struct pvr_gpu *pvr_gpu(void) {
    return &gpu;
}
