#include "drivers/pwmdac_jh7110.h"

#include "arch/riscv/mmu.h"
#include "core/errno.h"
#include "core/pcmcheck.h"
#include "drivers/crg_jh7110.h"
#include "drivers/gpio_jh7110.h"

#define REG_WDATA 0x0u
#define REG_CTRL 0x4u
#define REG_STATE 0x8u

#define CTRL_ENABLE (1u << 0)
#define CTRL_CENTRE (2u << 2) /* duty-cycle alignment: 00 left, 01 right, 10 centre */
#define CTRL_CNT_N_SHIFT 4u
#define CTRL_CNT_N_MASK 0x1ffu
#define CTRL_SIGNED (1u << 14) /* the MSB inverted: two's complement samples */

/* The TRM names bit 0 "FIFO full" and bit 1 "FIFO empty"; the hardware does the
 * opposite. Idle, it reads 1 (nothing in it); while Linux's DMA keeps it topped
 * up, 2 (refs/audio/2026-12-21-pwmdac-oracle.txt); and this driver measured
 * which (plan E3.1). */
#define STATE_EMPTY (1u << 0)
#define STATE_FULL (1u << 1)

#define CLK_AUDIO_ROOT 16u /* syscrg, from Linux's dt-bindings header (GPL-2.0 OR MIT) */
#define CLK_PWMDAC_CORE 158u
#define CORE_HZ 12288000u  /* 48 kHz x 256 counts */
#define COUNTS 256u

#define PIN_LEFT 33u /* the board's tree: GPOUT_SYS_PWMDAC_LEFT and _RIGHT, output enable 0 */
#define PIN_RIGHT 34u
#define SIG_LEFT 28u
#define SIG_RIGHT 29u
#define OEN_ALWAYS 0u

static volatile uint32_t *regs;
static uint64_t core_hz;
static phys_t fifo_at;
static uint32_t request;

/* The second cell of `dmas = <&dma N>`: the handshake line. */
static uint32_t request_of(const struct fdt *fdt, const char *path) {
    struct fdt_prop dmas;
    uint64_t line = 0;
    if (fdt_get_prop(fdt, path, "dmas", &dmas) != KERR_OK ||
        fdt_prop_cells(&dmas, 1, 1, &line) != KERR_OK) {
        return 0;
    }
    return (uint32_t)line;
}

/* The audio root's rate: PLL2 through its divider. 0 when unreadable. */
static uint64_t audio_root_hz(void) {
    volatile uint32_t *crg = crg_regs(CRG_SYS);
    uint32_t div;
    if (crg == NULL) {
        return 0;
    }
    div = crg[crg_clock_offset(CLK_AUDIO_ROOT) / 4u] & CRG_CLOCK_DIV_MASK;
    return div == 0u ? 0u : crg_pll2_hz() / div;
}

/* The core clock as near 12.288 MHz as the audio root divides to (Linux's
 * 614.4 MHz / 50 is exact). */
static int set_the_core_clock(void) {
    uint64_t root = audio_root_hz();
    uint32_t div = root == 0u ? 0u : (uint32_t)((root + CORE_HZ / 2u) / CORE_HZ);
    if (div == 0u || crg_set_divider(CRG_SYS, CLK_PWMDAC_CORE, div) != KERR_OK) {
        return KERR_RANGE;
    }
    core_hz = root / div;
    return KERR_OK;
}

static int route_the_pins(void) {
    int rc = gpio_jh7110_set_function(0, PIN_LEFT, SIG_LEFT, OEN_ALWAYS);
    return rc != KERR_OK ? rc : gpio_jh7110_set_function(0, PIN_RIGHT, SIG_RIGHT, OEN_ALWAYS);
}

int pwmdac_jh7110_init(const struct fdt *fdt, const char *path) {
    phys_t base = 0;
    uint64_t size = 0;
    int rc;
    if (fdt_device_reg(fdt, path, 0, &base, &size) != KERR_OK) {
        return KERR_NOENT;
    }
    rc = crg_enable_device(fdt, path);
    rc = rc != KERR_OK ? rc : set_the_core_clock();
    if (rc != KERR_OK) {
        return rc;
    }
    regs = mmu_map_device(base, size);
    if (regs == NULL) {
        return KERR_NOMEM;
    }
    regs[REG_CTRL / 4u] = 0;
    fifo_at = base + REG_WDATA;
    request = request_of(fdt, path);
    return route_the_pins();
}

uint32_t pwmdac_jh7110_rate(uint32_t cnt_n) {
    return (uint32_t)(core_hz / ((uint64_t)COUNTS * ((cnt_n & CTRL_CNT_N_MASK) + 1u)));
}

bool pwmdac_jh7110_cnt_n_for(uint32_t rate, uint32_t *cnt_n) {
    uint32_t times = 0;
    if (!pcmcheck_divider_for(core_hz, COUNTS, rate, CTRL_CNT_N_MASK + 1u, &times)) {
        return false;
    }
    *cnt_n = times - 1u;
    return true;
}

int pwmdac_jh7110_start(uint32_t cnt_n) {
    if (regs == NULL) {
        return KERR_NODEV;
    }
    regs[REG_CTRL / 4u] = CTRL_ENABLE | CTRL_CENTRE | CTRL_SIGNED | (cnt_n & CTRL_CNT_N_MASK) << CTRL_CNT_N_SHIFT;
    return KERR_OK;
}

void pwmdac_jh7110_stop(void) {
    if (regs != NULL) {
        regs[REG_CTRL / 4u] = 0;
    }
}

bool pwmdac_jh7110_full(void) {
    return regs != NULL && (regs[REG_STATE / 4u] & STATE_FULL) != 0u;
}

bool pwmdac_jh7110_empty(void) {
    return regs != NULL && (regs[REG_STATE / 4u] & STATE_EMPTY) != 0u;
}

void pwmdac_jh7110_put(uint32_t pair) {
    if (regs != NULL) {
        regs[REG_WDATA / 4u] = pair;
    }
}

uint32_t pwmdac_jh7110_ctrl(void) {
    return regs == NULL ? 0 : regs[REG_CTRL / 4u];
}

uint32_t pwmdac_jh7110_core_clock_word(void) {
    volatile uint32_t *crg = crg_regs(CRG_SYS);
    return crg == NULL ? 0 : crg[crg_clock_offset(CLK_PWMDAC_CORE) / 4u];
}

phys_t pwmdac_jh7110_fifo(void) {
    return fifo_at;
}

uint32_t pwmdac_jh7110_request(void) {
    return request;
}

uint64_t pwmdac_jh7110_core_hz(void) {
    return core_hz;
}
