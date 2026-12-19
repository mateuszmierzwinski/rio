/* pvr_start — see pvr_start.h. */
#include "drivers/pvr/pvr_start.h"

#include "core/errno.h"
#include "drivers/mmio_poll.h"
#include "drivers/pvr/pvr_regs.h"
#include "pvr_rogue_cr_defs.h"
#include "pvr_rogue_defs.h"
#include "pvr_rogue_mips.h"

#define RESET_ALL ROGUE_CR_SOFT_RESET__PBE2_XE__MASKFULL
#define LIMIT_US 1000000u
#define HALT_LIMIT_US 10000u /* each of eight waits, and the kernel lock is held */

/* POWER_EVENT switches the shader units' inner power; Linux learned its value
 * for this core by experiment (patch 0008), and has no names for the parts. */
#define CR_POWER_EVENT 0x0038u
#define POWER_EVENT_UNITS_UP 0xff000703u

/* This sequence leaves out what Linux does for other cores. */
static bool is_for(const struct pvr_device *c) {
    const struct pvr_device_features *f = &c->features;
    return f->has_mips && f->has_pbe2_in_xe && f->has_xe_tpu2 && f->has_sys_bus_secure_reset &&
           f->has_layout_mars && f->layout_mars != 0 && !f->has_xt_top_infrastructure &&
           f->phys_bus_width == 36 && f->slc_cache_line_size_bits < 1024 && c->quirks.has_brn63553;
}

/* The second register is written with the first, and reading both back makes
 * sure that the writes have arrived. */
static void soft_reset(uint64_t first, uint64_t second) {
    pvr_write64(ROGUE_CR_SOFT_RESET, first);
    pvr_write64(ROGUE_CR_SOFT_RESET2, second);
    (void)pvr_read64(ROGUE_CR_SOFT_RESET);
    (void)pvr_read64(ROGUE_CR_SOFT_RESET2);
}

static int units_up(void) {
    int rc;
    pvr_write32(CR_POWER_EVENT, POWER_EVENT_UNITS_UP);
    rc = pvr_poll32(ROGUE_CR_EVENT_STATUS, ROGUE_CR_EVENT_STATUS_POWER_COMPLETE_EN,
                    ROGUE_CR_EVENT_STATUS_POWER_COMPLETE_EN, LIMIT_US);
    if (rc == KERR_OK) {
        pvr_write32(CR_POWER_EVENT, 0);
        pvr_write32(ROGUE_CR_EVENT_CLEAR, ROGUE_CR_EVENT_STATUS_POWER_COMPLETE_EN);
    }
    return rc;
}

/* The GPU's own cache (SLC). */
static void cache_settings(const struct pvr_device *core) {
    uint32_t v = pvr_read32(ROGUE_CR_SLC_CTRL_MISC) & ROGUE_CR_SLC_CTRL_MISC_ENABLE_PSG_HAZARD_CHECK_EN;
    v |= ROGUE_CR_SLC_CTRL_MISC_ADDR_DECODE_MODE_PVR_HASH1 | ROGUE_CR_SLC_CTRL_MISC_BYPASS_BURST_COMBINER_EN;
    if (core->quirks.has_brn71242 && !core->features.has_gpu_multicore_support) {
        v |= ROGUE_CR_SLC_CTRL_MISC_LAZYWB_OVERRIDE_EN;
    }
    pvr_write32(ROGUE_CR_SLC_CTRL_MISC, v);
}

/* One page that the processor sees at `seen` is the one at `real`. The four
 * pairs of registers have the same fields. */
static void remap(uint32_t config1, uint32_t config2, uint32_t seen, phys_t real) {
    pvr_write64(config1, (uint64_t)seen | ROGUE_CR_MIPS_ADDR_REMAP1_CONFIG1_MODE_ENABLE_EN);
    pvr_write64(config2, (real & ~ROGUE_CR_MIPS_ADDR_REMAP1_CONFIG2_ADDR_OUT_CLRMSK) |
                             ROGUE_MIPSFW_BOOT_REMAP_LOG2_SEGMENT_SIZE);
}

static void processor_settings(const struct pvr_boot_places *at) {
    pvr_write32(ROGUE_CR_MIPS_WRAPPER_CONFIG,
                (ROGUE_MIPSFW_REGISTERS_VIRTUAL_BASE >> ROGUE_MIPSFW_WRAPPER_CONFIG_REGBANK_ADDR_ALIGN) |
                    (uint32_t)ROGUE_CR_MIPS_WRAPPER_CONFIG_BOOT_ISA_MODE_MICROMIPS);
    remap(ROGUE_CR_MIPS_ADDR_REMAP1_CONFIG1, ROGUE_CR_MIPS_ADDR_REMAP1_CONFIG2,
          ROGUE_MIPSFW_BOOT_REMAP_PHYS_ADDR_IN, at->boot_code);
    /* BRN 63553: address 0 must lead somewhere. */
    remap(ROGUE_CR_MIPS_ADDR_REMAP5_CONFIG1, ROGUE_CR_MIPS_ADDR_REMAP5_CONFIG2, 0, at->boot_code);
    remap(ROGUE_CR_MIPS_ADDR_REMAP2_CONFIG1, ROGUE_CR_MIPS_ADDR_REMAP2_CONFIG2,
          ROGUE_MIPSFW_DATA_REMAP_PHYS_ADDR_IN, at->boot_data);
    remap(ROGUE_CR_MIPS_ADDR_REMAP3_CONFIG1, ROGUE_CR_MIPS_ADDR_REMAP3_CONFIG2,
          ROGUE_MIPSFW_CODE_REMAP_PHYS_ADDR_IN, at->exceptions);
    pvr_write64(ROGUE_CR_MTS_GARTEN_WRAPPER_CONFIG, ROGUE_CR_MTS_GARTEN_WRAPPER_CONFIG_IDLE_CTRL_META);
    pvr_write32(ROGUE_CR_MIPS_DEBUG_CONFIG, 0);
}

/* Every access as one that no cache outside of the GPU answers. */
static void bus_settings(void) {
    pvr_write64(ROGUE_CR_AXI_ACE_LITE_CONFIGURATION,
                3ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_AWDOMAIN_NON_SNOOPING_SHIFT |
                    3ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_ARDOMAIN_NON_SNOOPING_SHIFT |
                    2ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_ARDOMAIN_CACHE_MAINTENANCE_SHIFT |
                    2ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_AWDOMAIN_COHERENT_SHIFT |
                    2ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_ARDOMAIN_COHERENT_SHIFT |
                    2ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_AWCACHE_COHERENT_SHIFT |
                    2ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_ARCACHE_COHERENT_SHIFT |
                    2ull << ROGUE_CR_AXI_ACE_LITE_CONFIGURATION_ARCACHE_CACHE_MAINTENANCE_SHIFT);
}

int pvr_start(const struct pvr_device *core, const struct pvr_boot_places *at) {
    int rc;
    if (!is_for(core)) {
        return KERR_NOTSUP;
    }
    pvr_write32(ROGUE_CR_SYS_BUS_SECURE, 0);
    (void)pvr_read32(ROGUE_CR_SYS_BUS_SECURE);
    soft_reset(RESET_ALL, ROGUE_CR_SOFT_RESET2_MASKFULL);
    rc = units_up();
    if (rc != KERR_OK) {
        pvr_write64(ROGUE_CR_SOFT_RESET, RESET_ALL);
        return rc;
    }
    soft_reset(RESET_ALL ^ ROGUE_CR_SOFT_RESET_RASCALDUSTS_EN, 0);
    soft_reset(ROGUE_CR_SOFT_RESET_GARTEN_EN, 0); /* all but the processor */
    cache_settings(core);
    processor_settings(at);
    bus_settings();
    mmio_spin_ns(3000u); /* 16 of its cycles at least, before and after */
    pvr_write64(ROGUE_CR_SOFT_RESET, 0);
    (void)pvr_read64(ROGUE_CR_SOFT_RESET);
    mmio_spin_ns(3000u);
    return KERR_OK;
}

static int all_quiet(void) {
    static const struct {
        uint32_t reg, want, mask;
    } waits[] = {
        {ROGUE_CR_BIF_STATUS_MMU, 0, (uint32_t)ROGUE_CR_BIF_STATUS_MMU_MASKFULL},
        {ROGUE_CR_BIFPM_STATUS_MMU, 0, (uint32_t)ROGUE_CR_BIFPM_STATUS_MMU_MASKFULL},
        {ROGUE_CR_BIF_READS_EXT_STATUS, 0, (uint32_t)ROGUE_CR_BIF_READS_EXT_STATUS_MASKFULL},
        {ROGUE_CR_BIFPM_READS_EXT_STATUS, 0, (uint32_t)ROGUE_CR_BIFPM_READS_EXT_STATUS_MASKFULL},
    };
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < sizeof waits / sizeof waits[0]; i++) {
        rc = pvr_poll32(waits[i].reg, waits[i].want, waits[i].mask, HALT_LIMIT_US);
    }
    rc = rc != KERR_OK ? rc : pvr_poll64(ROGUE_CR_SLC_STATUS1, 0, ROGUE_CR_SLC_STATUS1_MASKFULL, HALT_LIMIT_US);
    return rc != KERR_OK ? rc
                         : pvr_poll32(ROGUE_CR_MARS_IDLE, ROGUE_CR_MARS_IDLE_CPU_EN | ROGUE_CR_MARS_IDLE_MH_SYSARB0_EN,
                                      ROGUE_CR_MARS_IDLE_CPU_EN | ROGUE_CR_MARS_IDLE_MH_SYSARB0_EN, HALT_LIMIT_US);
}

int pvr_halt(void) {
    int rc;
    pvr_write32(ROGUE_CR_MTS_INTCTX_THREAD0_DM_ASSOC, 0); /* no work goes to it any more */
    pvr_write32(ROGUE_CR_MTS_BGCTX_THREAD0_DM_ASSOC, 0);
    rc = all_quiet();
    pvr_write64(ROGUE_CR_SOFT_RESET, RESET_ALL);
    return rc;
}

uint32_t pvr_irq_pending(void) {
    return pvr_read32(ROGUE_CR_MIPS_WRAPPER_IRQ_STATUS) & ROGUE_CR_MIPS_WRAPPER_IRQ_STATUS_EVENT_EN;
}

void pvr_irq_clear(void) {
    pvr_write32(ROGUE_CR_MIPS_WRAPPER_IRQ_CLEAR, ROGUE_CR_MIPS_WRAPPER_IRQ_CLEAR_EVENT_EN);
}
