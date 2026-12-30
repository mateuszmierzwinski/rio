#include "drivers/jpu_jh7110.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/crg_jh7110.h"
#include "drivers/pmu_jh7110.h"

/* StarFive's tree, `jpu@11900000` (its `reg` says 0x13090000): the unit's
 * registers, of which the last two lie at 0xc00, past the 0x300 the node
 * names. */
#define JPU_BASE 0x13090000ull
#define JPU_SIZE 0x1000ull
#define PMU_DOMAIN_VDEC (1u << 3) /* JH7110_PD_VDEC: the video decoder's, shared */
#define JPU_VERSION 0x0fcu

/* syscrg: the bus the unit hangs on first, then its own three clocks (apb, axi, core). */
static const uint32_t clocks[] = {76u /* noc bus, vdec axi */, 68u /* apb */, 66u /* axi */, 67u /* core */};
/* syscrg resets, let go in the same order: apb, axi, core. */
static const uint32_t resets[] = {46u, 44u, 45u};

static struct fdt tree; /* its blob stays */
static bool have_tree;
static volatile uint32_t *regs;

void jpu_jh7110_install(const struct fdt *fdt) {
    tree = *fdt;
    have_tree = true;
}

/* A clock without a gate is already running: not a failure. */
static int run_the_clocks(void) {
    for (uint32_t i = 0; i < sizeof clocks / sizeof clocks[0]; i++) {
        int rc = crg_enable_clock(CRG_SYS, clocks[i]);
        if (rc != KERR_OK && rc != KERR_NOTSUP) {
            kprintf("jpu: clock %u would not run (rc %d)\n", clocks[i], rc);
            return rc;
        }
    }
    return KERR_OK;
}

static int release_the_resets(void) {
    for (uint32_t i = 0; i < sizeof resets / sizeof resets[0]; i++) {
        int rc = crg_release_reset(CRG_SYS, resets[i]);
        if (rc != KERR_OK) {
            kprintf("jpu: reset %u was not released (rc %d)\n", resets[i], rc);
            return rc;
        }
    }
    return KERR_OK;
}

static int power_the_domain(void) {
    uint32_t why = 0;
    int rc = pmu_jh7110_init(&tree);
    rc = rc != KERR_OK ? rc : pmu_jh7110_power_on(PMU_DOMAIN_VDEC, &why);
    if (rc != KERR_OK) {
        kprintf("jpu: the power domain did not come on (rc %d, pmu status 0x%x)\n", rc, why);
    }
    return rc;
}

int jpu_jh7110_on(void) {
    void *at;
    int rc;
    if (regs != NULL) {
        return KERR_OK;
    }
    if (!have_tree) {
        return KERR_NODEV;
    }
    rc = power_the_domain();
    rc = rc != KERR_OK ? rc : run_the_clocks();
    rc = rc != KERR_OK ? rc : release_the_resets();
    at = rc == KERR_OK ? mmu_map_device(JPU_BASE, JPU_SIZE) : NULL;
    if (at == NULL) {
        return rc != KERR_OK ? rc : KERR_NOMEM;
    }
    regs = at;
    kprintf("jpu: on; product %u, revision 0x%x\n", jpu_jh7110_product(), jpu_jh7110_revision());
    return KERR_OK;
}

uint32_t jpu_jh7110_read(uint32_t offset) {
    return regs != NULL && offset < JPU_SIZE ? regs[offset / 4u] : 0u;
}

void jpu_jh7110_write(uint32_t offset, uint32_t value) {
    if (regs != NULL && offset < JPU_SIZE) {
        regs[offset / 4u] = value;
    }
}

uint32_t jpu_jh7110_product(void) {
    return jpu_jh7110_read(JPU_VERSION) >> 24 & 0xfu;
}

uint32_t jpu_jh7110_revision(void) {
    return jpu_jh7110_read(JPU_VERSION) & 0xffffffu;
}
