#include "drivers/vpu_jh7110.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/crg_jh7110.h"
#include "drivers/pmu_jh7110.h"
#include "lib/kfmt.h"

/* StarFive's tree, `vpu_dec@130A0000`: no node in the mainline tree the board
 * boots with, so the addresses are fixed here, as the display's are. */
#define VPU_BASE 0x130a0000ull
#define VPU_SIZE 0x10000ull
#define PMU_DOMAIN_VDEC (1u << 3) /* JH7110_PD_VDEC */

/* Registers read for the identity (byte offsets). */
#define VPU_BUSY_STATUS 0x0070u
#define VPU_VCPU_STATUS 0x0078u
#define VPU_PRODUCT_NAME 0x1040u
#define VPU_PRODUCT_NUMBER 0x1044u

/* syscrg: the bus the unit hangs on first, then its own four clocks. */
static const uint32_t clocks[] = {76u /* noc bus, vdec axi */, 70u /* axi */, 71u /* bpu */, 72u /* vce */, 73u /* apb */};
/* syscrg resets: axi, bpu, vce, apb, and the memory beside the unit. */
static const uint32_t resets[] = {47u, 48u, 49u, 50u, 53u};

static struct fdt tree; /* its blob stays */
static bool have_tree;
static volatile uint32_t *regs;
static int last_rc = KERR_NODEV;

void vpu_jh7110_install(const struct fdt *fdt) {
    tree = *fdt;
    have_tree = true;
}

/* A clock without a gate is already running: not a failure. */
static int run_the_clocks(void) {
    for (uint32_t i = 0; i < sizeof clocks / sizeof clocks[0]; i++) {
        int rc = crg_enable_clock(CRG_SYS, clocks[i]);
        if (rc != KERR_OK && rc != KERR_NOTSUP) {
            kprintf("vpu: clock %u would not run (rc %d)\n", clocks[i], rc);
            return rc;
        }
    }
    return KERR_OK;
}

static int release_the_resets(void) {
    for (uint32_t i = 0; i < sizeof resets / sizeof resets[0]; i++) {
        int rc = crg_release_reset(CRG_SYS, resets[i]);
        if (rc != KERR_OK) {
            kprintf("vpu: reset %u was not released (rc %d)\n", resets[i], rc);
            return rc;
        }
    }
    return KERR_OK;
}

/* How the power domain's settling time is waited out: NULL spins. A program's
 * first open of the unit after a boot is what turns it on, and a spin there
 * was 36 ms in one hold of the kernel lock, the longest of a browser's
 * start (plan K4.2, 2026-12-29); the kernel gives a wait that sleeps. */
static void (*wait_until)(uint64_t ns);

void vpu_jh7110_set_wait(void (*sleep_until)(uint64_t ns)) {
    wait_until = sleep_until;
}

static int power_the_domain(void) {
    uint32_t why = 0;
    int rc = pmu_jh7110_init(&tree);
    rc = rc != KERR_OK ? rc : pmu_jh7110_power_on_waiting(PMU_DOMAIN_VDEC, &why, wait_until);
    if (rc != KERR_OK) {
        kprintf("vpu: the power domain did not come on (rc %d, pmu status 0x%x)\n", rc, why);
    }
    return rc;
}

int vpu_jh7110_on(void) {
    void *at;
    if (regs != NULL) {
        return KERR_OK;
    }
    if (!have_tree) {
        return last_rc = KERR_NODEV;
    }
    last_rc = power_the_domain();
    last_rc = last_rc != KERR_OK ? last_rc : run_the_clocks();
    last_rc = last_rc != KERR_OK ? last_rc : release_the_resets();
    if (last_rc != KERR_OK) {
        return last_rc;
    }
    at = mmu_map_device(VPU_BASE, VPU_SIZE);
    if (at == NULL) {
        return last_rc = KERR_NOMEM;
    }
    regs = at;
    kprintf("vpu: on; product code 0x%x\n", vpu_jh7110_read(VPU_PRODUCT_NUMBER));
    return KERR_OK;
}

uint32_t vpu_jh7110_read(uint32_t offset) {
    return regs != NULL && offset < VPU_SIZE ? regs[offset / 4u] : 0u;
}

void vpu_jh7110_write(uint32_t offset, uint32_t value) {
    if (regs != NULL && offset < VPU_SIZE) {
        regs[offset / 4u] = value;
    }
}

static void vpu_jh7110_identity(struct vpu_identity *id) {
    id->on = regs != NULL;
    id->rc = last_rc;
    id->product_name = vpu_jh7110_read(VPU_PRODUCT_NAME);
    id->product_code = vpu_jh7110_read(VPU_PRODUCT_NUMBER);
    id->vcpu_status = vpu_jh7110_read(VPU_VCPU_STATUS);
    id->busy = vpu_jh7110_read(VPU_BUSY_STATUS);
}

uint32_t vpu_jh7110_status(char *out, uint32_t room) {
    struct vpu_identity id;
    size_t at;
    vpu_jh7110_identity(&id);
    if (!id.on) {
        at = kfmt_snprintf(out, room, "state: off (rc %d)\n", id.rc);
        return at < room ? (uint32_t)at : room;
    }
    at = kfmt_snprintf(out, room,
                       "state: on\nproduct_name: 0x%x\nproduct_code: 0x%x%s\nvcpu_status: 0x%x\nbusy: 0x%x\n",
                       id.product_name, id.product_code, id.product_code == VPU_WAVE511_CODE ? " (WAVE511)" : "",
                       id.vcpu_status, id.busy);
    return at < room ? (uint32_t)at : room;
}
