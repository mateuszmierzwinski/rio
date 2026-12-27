/* pvr_power — see pvr_power.h. */
#include "drivers/pvr/pvr_power.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/console.h"
#include "core/klog.h"
#include "core/errno.h"
#include "drivers/crg_jh7110.h"
#include "drivers/mmio_poll.h"
#include "drivers/pmu_jh7110.h"

/* System generator ids (docs/gpu/jh7110-gpu-hw.md). */
#define CLK_GPU_ROOT 3u /* a mux: 0 is PLL2, 1 is PLL1 */
#define CLK_GPU_CORE 45u /* a divider, 1 to 7, without a gate */
#define CLK_GPU_CORE_CLK 46u
#define CLK_GPU_SYS 47u
#define CLK_GPU_APB 48u
#define CLK_GPU_RTC 49u
#define CLK_GPU_AXI 50u
#define RST_GPU_APB 21u
#define RST_GPU_DOMA 22u

#define GPU_ROOT_PLL2 0u
/* The core's clock is PLL2 (1228.8 MHz on this board) divided by this: by 2
 * since 2026-12-26, 614.4 MHz (Matt's decision; StarFive's own platform code
 * runs the core at 594 MHz, on a PLL2 of 1188). By 3, 409.6 MHz, is what
 * mainline Linux and RIO ran it at until then: `minikern.pvrclk=3`. */
#define CORE_DIVIDER_DEFAULT 2u
#define CORE_DIVIDER_MOST 7u

static uint32_t core_divider = CORE_DIVIDER_DEFAULT;

void pvr_power_core_divider(uint32_t divider) {
    core_divider = divider >= 2u && divider <= CORE_DIVIDER_MOST ? divider : CORE_DIVIDER_DEFAULT;
}
#define CLOCK_ON (1u << CRG_CLOCK_ENABLE_BIT)

static const uint32_t gates[] = {CLK_GPU_SYS, CLK_GPU_AXI, CLK_GPU_APB, CLK_GPU_CORE_CLK, CLK_GPU_RTC};
#define GATES (sizeof gates / sizeof gates[0])

static uint32_t clock_word(uint32_t id) {
    return crg_regs(CRG_SYS)[crg_clock_offset(id) / 4u];
}

static uint32_t power_ons;

bool pvr_power_first(void) {
    return power_ons <= 1u;
}

static void say_clocks(const char *when) {
    if (!pvr_power_first()) {
        return;
    }
    klog_kept("pvr: clocks %s: root %08x core %08x core_clk %08x sys %08x apb %08x rtc %08x axi %08x\n",
            when, clock_word(CLK_GPU_ROOT), clock_word(CLK_GPU_CORE), clock_word(CLK_GPU_CORE_CLK),
            clock_word(CLK_GPU_SYS), clock_word(CLK_GPU_APB), clock_word(CLK_GPU_RTC),
            clock_word(CLK_GPU_AXI));
}

static int power_domain_on(const struct fdt *fdt, void (*wait_until)(uint64_t ns)) {
    uint32_t why = 0, before;
    int rc = pmu_jh7110_init(fdt);
    before = pmu_jh7110_domains_on();
    rc = rc != KERR_OK ? rc : pmu_jh7110_power_on_waiting(PMU_DOMAIN_GPUA, &why, wait_until);
    if (rc == KERR_OK && !pvr_power_first()) {
        return rc;
    }
    if (rc != KERR_OK) {
        kprintf("pvr: power domain GPUA did NOT come on (rc %d, domains on %02x, before %02x, status %08x)\n", rc,
                pmu_jh7110_domains_on(), before, why);
        return rc;
    }
    klog_kept("pvr: power domain GPUA on (domains on %02x, before %02x)\n", pmu_jh7110_domains_on(), before);
    return rc;
}

uint64_t pvr_core_hz(void) {
    uint32_t divider;
    if (!crg_present(CRG_SYS) || (clock_word(CLK_GPU_CORE_CLK) & CLOCK_ON) == 0 ||
        (clock_word(CLK_GPU_ROOT) & CRG_CLOCK_MUX_MASK) >> 24 != GPU_ROOT_PLL2) {
        return 0;
    }
    divider = clock_word(CLK_GPU_CORE) & CRG_CLOCK_DIV_MASK;
    return divider == 0 ? 0 : crg_pll2_hz() / divider;
}

static int clocks_on(void) {
    int rc = crg_select_parent(CRG_SYS, CLK_GPU_ROOT, GPU_ROOT_PLL2);
    rc = rc != KERR_OK ? rc : crg_set_divider(CRG_SYS, CLK_GPU_CORE, core_divider);
    for (uint32_t i = 0; rc == KERR_OK && i < GATES; i++) {
        rc = crg_enable_clock(CRG_SYS, gates[i]);
    }
    return rc;
}

/* 1 us before each: more than the 32 cycles the core needs between them. */
static int out_of_reset(void) {
    int rc;
    mmio_spin_ns(1000u);
    rc = crg_release_reset(CRG_SYS, RST_GPU_APB);
    mmio_spin_ns(1000u);
    return rc != KERR_OK ? rc : crg_release_reset(CRG_SYS, RST_GPU_DOMA);
}

int pvr_power_on(const struct fdt *fdt, void (*wait_until)(uint64_t ns)) {
    int rc;
    power_ons++;
    rc = crg_present(CRG_SYS) ? power_domain_on(fdt, wait_until) : KERR_NODEV;
    if (rc != KERR_OK) {
        return rc;
    }
    say_clocks("as found");
    rc = clocks_on();
    say_clocks("set");
    rc = rc != KERR_OK ? rc : out_of_reset();
    if (rc != KERR_OK) {
        kprintf("pvr: clocks or resets failed (rc %d); off again\n", rc);
        pvr_power_off();
        return rc;
    }
    if (!pvr_power_first()) {
        return KERR_OK;
    }
    klog_kept("pvr: core at %llu kHz (PLL2 %llu kHz / %u)\n", (unsigned long long)(pvr_core_hz() / 1000u),
            (unsigned long long)(crg_pll2_hz() / 1000u), core_divider);
    return KERR_OK;
}

void pvr_power_off(void) {
    if (!crg_present(CRG_SYS)) {
        return;
    }
    (void)crg_hold_reset(CRG_SYS, RST_GPU_DOMA);
    mmio_spin_ns(1000u);
    (void)crg_hold_reset(CRG_SYS, RST_GPU_APB);
    for (uint32_t i = GATES; i > 0; i--) {
        (void)crg_disable_clock(CRG_SYS, gates[i - 1u]);
    }
}
