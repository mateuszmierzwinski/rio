#include "drivers/display_jh7110.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/display_mode.h"
#include "core/errno.h"
#include "core/hotplug.h"
#include "drivers/ccache_jh7110.h"
#include "drivers/crg_jh7110.h"
#include "drivers/dc8200.h"
#include "drivers/display_vsync.h"
#include "drivers/gpio_jh7110.h"
#include "drivers/i2c_dw.h"
#include "drivers/inno_hdmi.h"
#include "drivers/mmio_poll.h"
#include "drivers/pmu_jh7110.h"
#include "lib/kfmt.h"

/* Fixed addresses: the tree this firmware passes has no display nodes
 * (docs/DISPLAY.md §0.2), so these are the TRM's memory map. */
#define DC8200_BASE 0x29400000ull
#define HDMI_BASE 0x29590000ull

/* System clocks feeding VOUT, and their resets (syscrg ids, §2.2). */
#define SYSCLK_VOUT_SRC 58u
#define SYSCLK_NOC_BUS_DISP_AXI 60u
#define SYSCLK_VOUT_TOP_AHB 61u
#define SYSCLK_VOUT_TOP_AXI 62u
#define SYSCLK_VOUT_TOP_HDMI_MCLK 63u
#define SYSRST_NOC_BUS_DISP_AXI 26u
#define SYSRST_VOUT_TOP_SRC 43u

/* The VOUT clock generator's own (voutcrg ids, §2.3). */
#define VOUTCLK_DC8200_PIX 1u
#define VOUTCLK_DC8200_AXI 4u
#define VOUTCLK_DC8200_CORE 5u
#define VOUTCLK_DC8200_AHB 6u
#define VOUTCLK_DC8200_PIX0 7u
#define VOUTCLK_DC8200_PIX1 8u
#define VOUTCLK_TOP_LCD 9u
#define VOUTCLK_HDMI_MCLK 15u
#define VOUTCLK_HDMI_BCLK 16u
#define VOUTCLK_HDMI_SYS 17u
#define VOUTRST_DC8200_AXI 0u
#define VOUTRST_DC8200_AHB 1u
#define VOUTRST_DC8200_CORE 2u
#define VOUTRST_HDMI_TX 9u

/* The pixel clock (§2.4). Mux 0 is a divider of PLL2, written for 1188 MHz:
 * 8 for 148.5 MHz, 16 for 74.25. PLL2 runs at 1228.8 MHz on this board, so
 * that clock is 3.4 % fast (62 frames a second). Mux 1 is the transmitter's
 * own PLL, exact from the 24 MHz crystal, as StarFive's Linux uses: it runs
 * only once the transmitter's PLLs are locked. The divider stays the clock
 * until then, so the controller's registers answer, and is the fallback. */
#define PLL2_KHZ 1188000u
#define PIX0_FROM_DIVIDER 0u
#define PIX0_FROM_TRANSMITTER 1u

/* The HDMI pins (sys GPIO, §1.7): DDC clock and data are the
 * transmitter's own I²C master, hot-plug an input. */
#define PIN_DDC_SCL 0u
#define PIN_DDC_SDA 1u
#define PIN_HPD 15u
#define SIG_OUT_DDC_SCL 11u
#define SIG_OUT_DDC_SDA 12u
#define SIG_OEN_DDC_SCL 3u
#define SIG_OEN_DDC_SDA 4u
#define SIG_IN_DDC_SCL 6u
#define SIG_IN_DDC_SDA 7u
#define SIG_IN_HPD 8u

/* The PMIC's output-enable register and the HDMI rails' bits (§1.3). */
#define PMIC_BUS "/soc/i2c@12050000"
#define PMIC_ADDR 0x36u
#define PMIC_OUTPUT_ENABLE 0x11u
#define PMIC_ALDO3_1V8 (1u << 2)
#define PMIC_ALDO5_0V9 (1u << 4)

/* The scanout, once it is started. Written by the bring-up before the
 * refresh hook is registered, and by that hook only after (it also runs the
 * hot-plug watcher, so freezing and thawing happen there).
 *
 * `up`: powered and clocked, with a framebuffer to show. `frozen`: shown
 * nowhere — no monitor, so the controller is stopped, its pixel clocks are
 * gated and the transmitter is powered down. */
struct scanout {
    bool up;
    bool frozen;
    phys_t fb;
    uint64_t bytes;
    uint32_t stride;
    phys_t shown;          /* the picture programs last asked for: the console's, or a card client's */
    uint32_t shown_stride;
    const struct display_timing *mode;
    uint64_t refreshes;
    uint64_t last_refresh_us;
    struct hotplug monitor;
    uint32_t plugs;
    uint32_t unplugs;
    uint32_t failed_thaws;
};

/* What the last start found, for `/proc/display`: written only by the
 * start, before anything can read it. */
struct display_status {
    bool tried;
    bool fell_back;
    uint32_t width;
    uint32_t height;
    uint32_t refresh_mhz;
    uint32_t expected_mhz;
    int result;
};

static struct display_status status;

static struct scanout display;

/* `minikern.hdmiclk=divider`: keep PLL2's divider as the pixel clock (the
 * control for E2.5). Set before the display starts, read only by it. */
static bool pixel_clock_from_divider;

void display_jh7110_pixel_clock_from_divider(bool on) {
    pixel_clock_from_divider = on;
}

/* `minikern.unplugdark` and `minikern.nomonitor`: set before the display
 * starts, read only after. */
static bool dark_without_monitor;
static bool monitor_ignored;

void display_jh7110_dark_without_monitor(bool on) {
    dark_without_monitor = on;
}

void display_jh7110_ignore_the_monitor(bool on) {
    monitor_ignored = on;
}

/* Whether the hot-plug line is high: a monitor pulls it up. The pad reads
 * with the display's clocks gated, so a frozen display can watch it. */
static bool monitor_on_the_line(void) {
    bool hpd = false;
    (void)gpio_jh7110_read(0, PIN_HPD, &hpd);
    return hpd && !monitor_ignored;
}

/* Step 1: what the board says before anything is touched. Answers whether
 * a monitor is there. */
static bool report_the_starting_state(const struct fdt *fdt) {
    struct i2c_dw bus;
    uint8_t enables = 0;
    bool hpd;
    (void)gpio_jh7110_set_input(0, PIN_HPD);
    hpd = monitor_on_the_line();
    kprintf("display: hot-plug line (GPIO %u) %s\n", PIN_HPD,
            hpd ? "high: a monitor is connected" : "low: no monitor seen");
    if (i2c_dw_init(&bus, fdt, PMIC_BUS) != KERR_OK ||
        i2c_dw_read_u8(&bus, PMIC_ADDR, PMIC_OUTPUT_ENABLE, &enables) != KERR_OK) {
        kprintf("display: PMIC output enables could not be read\n");
        return hpd;
    }
    kprintf("display: PMIC 0x11 = %02x: HDMI 1.8 V rail %s, 0.9 V rail %s\n", enables,
            (enables & PMIC_ALDO3_1V8) != 0 ? "on" : "OFF",
            (enables & PMIC_ALDO5_0V9) != 0 ? "on" : "OFF");
    return hpd;
}

/* Step 2: DDC clock and data driven by the transmitter's master and read
 * back by it; hot-plug routed to it as an input. */
static int give_the_pins_to_hdmi(void) {
    int rc = gpio_jh7110_set_function(0, PIN_DDC_SCL, SIG_OUT_DDC_SCL, SIG_OEN_DDC_SCL);
    rc = rc != KERR_OK ? rc : gpio_jh7110_set_function(0, PIN_DDC_SDA, SIG_OUT_DDC_SDA, SIG_OEN_DDC_SDA);
    rc = rc != KERR_OK ? rc : gpio_jh7110_route_input(0, SIG_IN_DDC_SCL, PIN_DDC_SCL);
    rc = rc != KERR_OK ? rc : gpio_jh7110_route_input(0, SIG_IN_DDC_SDA, PIN_DDC_SDA);
    return rc != KERR_OK ? rc : gpio_jh7110_route_input(0, SIG_IN_HPD, PIN_HPD);
}

/* Step 3. */
static int power_the_domain(const struct fdt *fdt) {
    uint32_t why = 0;
    int rc = pmu_jh7110_init(fdt);
    rc = rc != KERR_OK ? rc : pmu_jh7110_power_on(PMU_DOMAIN_VOUT, &why);
    kprintf("display: VOUT power domain %s (domains on %02x, status %08x)\n",
            rc == KERR_OK ? "on" : "did NOT come on", pmu_jh7110_domains_on(), why);
    return rc;
}

/* Enables each clock of a list, stopping at the first that will not. */
static int enable_clocks(enum crg_domain d, const uint32_t *ids, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        int rc = crg_enable_clock(d, ids[i]);
        if (rc != KERR_OK) {
            kprintf("display: clock %u of generator %u would not enable (rc %d)\n", ids[i],
                    (uint32_t)d, rc);
            return rc;
        }
    }
    return KERR_OK;
}

static int release_resets(enum crg_domain d, const uint32_t *ids, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        int rc = crg_release_reset(d, ids[i]);
        if (rc != KERR_OK) {
            kprintf("display: reset %u of generator %u would not release (rc %d)\n", ids[i],
                    (uint32_t)d, rc);
            return rc;
        }
    }
    return KERR_OK;
}

/* Step 4a: the system side. Each clock before its reset — a reset released
 * under a gated clock can hang for ever. */
static int clock_the_system_side(void) {
    static const uint32_t noc[] = {SYSCLK_NOC_BUS_DISP_AXI};
    static const uint32_t noc_reset[] = {SYSRST_NOC_BUS_DISP_AXI};
    static const uint32_t top[] = {SYSCLK_VOUT_SRC, SYSCLK_VOUT_TOP_AXI, SYSCLK_VOUT_TOP_AHB,
                                   SYSCLK_VOUT_TOP_HDMI_MCLK};
    static const uint32_t top_reset[] = {SYSRST_VOUT_TOP_SRC};
    int rc = enable_clocks(CRG_SYS, noc, 1u);
    rc = rc != KERR_OK ? rc : release_resets(CRG_SYS, noc_reset, 1u);
    rc = rc != KERR_OK ? rc : enable_clocks(CRG_SYS, top, sizeof top / sizeof top[0]);
    return rc != KERR_OK ? rc : release_resets(CRG_SYS, top_reset, 1u);
}

/* Step 4b: inside VOUT — the pixel clock divided for the mode, the
 * controller's and transmitter's clocks, then their resets. */
static int clock_the_display_side(uint32_t pixel_khz) {
    static const uint32_t clocks[] = {VOUTCLK_DC8200_AXI, VOUTCLK_DC8200_CORE, VOUTCLK_DC8200_AHB,
                                      VOUTCLK_DC8200_PIX1, VOUTCLK_TOP_LCD, VOUTCLK_HDMI_MCLK,
                                      VOUTCLK_HDMI_BCLK, VOUTCLK_HDMI_SYS};
    static const uint32_t resets[] = {VOUTRST_DC8200_AXI, VOUTRST_DC8200_AHB, VOUTRST_DC8200_CORE,
                                      VOUTRST_HDMI_TX};
    int rc = crg_set_divider(CRG_VOUT, VOUTCLK_DC8200_PIX, PLL2_KHZ / pixel_khz);
    rc = rc != KERR_OK ? rc : crg_select_parent(CRG_VOUT, VOUTCLK_DC8200_PIX0, PIX0_FROM_DIVIDER);
    rc = rc != KERR_OK ? rc : crg_enable_clock(CRG_VOUT, VOUTCLK_DC8200_PIX0);
    rc = rc != KERR_OK ? rc : enable_clocks(CRG_VOUT, clocks, sizeof clocks / sizeof clocks[0]);
    return rc != KERR_OK ? rc : release_resets(CRG_VOUT, resets, sizeof resets / sizeof resets[0]);
}

/* Step 4's evidence: a controller that is powered, clocked and out of
 * reset answers with its revision. */
static int check_the_controller_answers(void) {
    uint32_t rev;
    int rc = dc8200_init(DC8200_BASE);
    if (rc != KERR_OK) {
        return rc;
    }
    rev = dc8200_revision();
    kprintf("display: DC8200 revision %04x (%s), model %04x, customer %03x\n", rev,
            rev == DC8200_REVISION ? "powered and clocked" : "NOT the expected 5720",
            dc8200_model(), dc8200_customer());
    return rev == DC8200_REVISION && dc8200_model() == DC8200_MODEL ? KERR_OK : KERR_NODEV;
}

/* The VOUT generator's pixel-clock registers, as the controller is
 * started: the divider, pix0's gate and mux, and pix1 and the LCD clock. */
static void clock_report(void) {
    volatile uint32_t *v = crg_regs(CRG_VOUT);
    if (v != NULL) {
        kprintf("display: voutcrg pix %08x pix0 %08x pix1 %08x lcd %08x resets %08x/%08x\n",
                v[VOUTCLK_DC8200_PIX], v[VOUTCLK_DC8200_PIX0], v[VOUTCLK_DC8200_PIX1],
                v[VOUTCLK_TOP_LCD], v[0x48u / 4u], v[0x4cu / 4u]);
    }
}

/* The monitor's EDID as last read, for the display card (E2.7). */
static struct {
    bool valid;
    uint8_t block[EDID_BLOCK_BYTES];
    struct edid_info info;
} monitor_edid;

/* Step 5's EDID: who the monitor says it is, and what it prefers. A
 * failure is reported, not fatal — a monitor without DDC still shows. */
static void report_the_monitor(void) {
    uint8_t block[EDID_BLOCK_BYTES];
    struct edid_info e;
    int rc = inno_hdmi_read_edid(0, block);
    monitor_edid.valid = rc == KERR_OK && display_edid_parse(block, &e) == KERR_OK;
    if (monitor_edid.valid) {
        for (uint32_t i = 0; i < EDID_BLOCK_BYTES; i++) {
            monitor_edid.block[i] = block[i];
        }
        monitor_edid.info = e;
    }
    if (!monitor_edid.valid) {
        kprintf("display: EDID %s (rc %d; first bytes %02x %02x %02x)\n",
                rc == KERR_OK ? "is not valid" : "could not be read", rc, block[0], block[1],
                block[2]);
        return;
    }
    kprintf("display: monitor %s %04x \"%s\", prefers %ux%u at %u kHz\n", e.vendor, e.product,
            e.name, e.preferred.hactive, e.preferred.vactive, e.preferred.pixel_khz);
}

/* Step 5. */
static int start_the_transmitter(const struct display_timing *t) {
    const char *why = "";
    int rc;
    kprintf("display: transmitter sees hot-plug %s\n", inno_hdmi_hotplug() ? "high" : "low");
    report_the_monitor();
    rc = inno_hdmi_set_mode(t, &why);
    kprintf("display: HDMI %ux%u, PLLs %s%s\n", t->hactive, t->vactive,
            rc == KERR_OK ? "locked, TMDS on" : "NOT locked: ", why);
    if (rc == KERR_OK && inno_hdmi_in_hdmi_mode()) {
        kprintf("display: HDMI mode, AVI infoframe for VIC %u %s\n", t->vic,
                inno_hdmi_infoframe_reads_back() ? "reads back as sent"
                                                 : "does NOT read back as sent");
    }
    return rc;
}

/* Frame periods timed for the rate (half a second at 60 Hz, as the boot
 * always waited; the timer resolves it to a few parts per million), and how
 * long to wait for them. */
#define RATE_PERIODS 30u
/* After a monitor is plugged in: 50 ms, held by the refresh beat. */
#define RATE_PERIODS_ON_THAW 3u
#define RATE_TIMEOUT_NS 1000000000ull
/* "Running": within 5 % of the mode's rate. "Exact": E2.5's ± 0.1 Hz. */
#define RATE_RUNNING_PERMILLE 50u
#define RATE_EXACT_MHZ 100u

/* The refresh rate in millihertz, from the controller's own vsync flag:
 * `periods` timed between the first vsync and the last, to the timer's
 * 0.25 µs. 0 when the vsyncs stop coming. */
static uint32_t measure_the_refresh_mhz(uint32_t periods) {
    uint64_t deadline = timer_ns() + RATE_TIMEOUT_NS;
    uint64_t first = 0, last = 0;
    uint32_t seen = 0;
    dc8200_arm_vsync();
    while (seen <= periods && timer_ns() < deadline) {
        if (dc8200_vsync_seen()) {
            last = timer_ns();
            first = seen == 0u ? last : first;
            seen++;
        }
    }
    return seen > periods ? display_measured_mhz(periods, last - first) : 0u;
}

/* Which clock the controller's pixels come from, as voutcrg says. */
static const char *pixel_clock_name(void) {
    volatile uint32_t *v = crg_regs(CRG_VOUT);
    uint32_t mux = v == NULL ? 0u : (v[VOUTCLK_DC8200_PIX0] & CRG_CLOCK_MUX_MASK) >> 24;
    return mux == PIX0_FROM_TRANSMITTER ? "the transmitter's PLL" : "PLL2's divider";
}

/* Step 6's evidence: **frames pass at the mode's rate**, counted by the
 * controller's own vsync flag, and the plane keeps up. (The scan-position
 * register reads 0 on this revision whether it runs or not, so it proves
 * nothing — measured 2026-10-31.) A controller that stands still logs its
 * registers. */
static int check_the_scanout_runs(const struct display_timing *t, uint32_t periods) {
    uint32_t want = display_mode_refresh_mhz(t);
    uint32_t got = measure_the_refresh_mhz(periods);
    status.refresh_mhz = got;
    status.expected_mhz = want;
    bool running = display_rate_within(got, want, want / 1000u * RATE_RUNNING_PERMILLE);
    kprintf("display: %u.%03u Hz over %u frames (%u.%03u expected, %s), pixels from %s, "
            "underflow %s — %s\n",
            got / 1000u, got % 1000u, periods, want / 1000u, want % 1000u,
            display_rate_within(got, want, RATE_EXACT_MHZ) ? "exact" : "NOT exact",
            pixel_clock_name(), dc8200_underflow() ? "YES" : "no",
            running ? "scanning out" : "NOT at the mode's rate");
    if (!running) {
        clock_report();
        dc8200_report();
    }
    return running ? KERR_OK : KERR_IO;
}

/* Gates pix0 while its mux moves to `mux`, so the switch cannot glitch. */
static int switch_the_pixel_clock(uint32_t mux) {
    int rc = crg_disable_clock(CRG_VOUT, VOUTCLK_DC8200_PIX0);
    rc = rc != KERR_OK ? rc : crg_select_parent(CRG_VOUT, VOUTCLK_DC8200_PIX0, mux);
    return rc != KERR_OK ? rc : crg_enable_clock(CRG_VOUT, VOUTCLK_DC8200_PIX0);
}

/* Step 5b, after the transmitter's PLLs lock: its pixel clock to the
 * controller, unless `minikern.hdmiclk=divider` keeps the divider. */
static int take_the_transmitters_pixel_clock(void) {
    int rc;
    if (pixel_clock_from_divider) {
        kprintf("display: pixel clock kept on PLL2's divider (minikern.hdmiclk=divider)\n");
        return KERR_OK;
    }
    rc = switch_the_pixel_clock(PIX0_FROM_TRANSMITTER);
    if (rc != KERR_OK) {
        kprintf("display: the pixel clock could not be moved to the transmitter (rc %d)\n", rc);
    }
    return rc;
}

/* Step 6's fallback: a scanout that does not run on the transmitter's
 * clock is tried once more on the divider, as before E2.5, and says so. */
static int check_or_fall_back_to_the_divider(const struct display_timing *t, uint32_t periods) {
    int rc = check_the_scanout_runs(t, periods);
    if (rc == KERR_OK || pixel_clock_from_divider) {
        return rc;
    }
    kprintf("display: no scanout on the transmitter's clock; falling back to PLL2's divider\n");
    status.fell_back = true;
    rc = switch_the_pixel_clock(PIX0_FROM_DIVIDER);
    return rc != KERR_OK ? rc : check_the_scanout_runs(t, periods);
}

/* Step 6. */
static int start_the_scanout(phys_t fb, uint64_t bytes, uint32_t stride,
                             const struct display_timing *t, uint32_t periods) {
    int rc = ccache_flush_range(fb, bytes);
    if (rc != KERR_OK) {
        kprintf("display: the L2 cannot be flushed (rc %d); the picture may be stale\n", rc);
    }
    rc = dc8200_scanout(fb, stride, t);
    if (rc != KERR_OK) {
        kprintf("display: scanout refused (rc %d)%s\n", rc,
                rc == KERR_RANGE ? ": the framebuffer is above 4 GiB" : "");
        return rc;
    }
    return check_or_fall_back_to_the_divider(t, periods);
}

/* Steps 2 to 4, which only power and clock: no mode in them. */
static int power_and_clock(const struct fdt *fdt, const struct display_timing *t) {
    int rc = give_the_pins_to_hdmi();
    if (rc != KERR_OK) {
        kprintf("display: the HDMI pins could not be assigned (rc %d)\n", rc);
        return rc;
    }
    rc = power_the_domain(fdt);
    rc = rc != KERR_OK ? rc : clock_the_system_side();
    rc = rc != KERR_OK ? rc : clock_the_display_side(t->pixel_khz);
    return rc != KERR_OK ? rc : check_the_controller_answers();
}

/* The clocks that run at the pixel rate: gated while frozen. */
static const uint32_t pixel_clocks[] = {VOUTCLK_DC8200_PIX0, VOUTCLK_DC8200_PIX1,
                                        VOUTCLK_TOP_LCD};
#define PIXEL_CLOCKS (sizeof pixel_clocks / sizeof pixel_clocks[0])
#define ONE_FRAME_NS 20000000ull /* a 60 Hz frame and some: the last fetch ends */
#define NO_VSYNC_WINDOW_NS 50000000ull

/* Steps 5 and 6 on the transmitter already mapped: its PLLs, the pixel
 * clock from them, and the picture, timed over `periods` frames. */
static int show_on_the_monitor(uint32_t periods) {
    int rc = start_the_transmitter(display.mode);
    rc = rc != KERR_OK ? rc : take_the_transmitters_pixel_clock();
    return rc != KERR_OK ? rc
                         : start_the_scanout(display.fb, display.bytes, display.stride,
                                             display.mode, periods);
}

/* Whether every pixel clock's gate reads closed. */
static bool pixel_clocks_gated(void) {
    volatile uint32_t *v = crg_regs(CRG_VOUT);
    for (uint32_t i = 0; v != NULL && i < PIXEL_CLOCKS; i++) {
        if ((v[pixel_clocks[i]] & (1u << 31)) != 0) {
            return false;
        }
    }
    return v != NULL;
}

/* Whether a vsync comes within NO_VSYNC_WINDOW_NS: none may, frozen. */
static bool a_vsync_comes(void) {
    uint64_t until = timer_ns() + NO_VSYNC_WINDOW_NS;
    dc8200_arm_vsync();
    while (timer_ns() < until) {
        if (dc8200_vsync_seen()) {
            return true;
        }
    }
    return false;
}

/* Stops showing: the controller first (its clock is the transmitter's),
 * then the pixel clocks, then the transmitter. Proved by the gates reading
 * closed and no vsync coming. */
static int freeze(void) {
    display_vsync_hold(true);
    dc8200_stop();
    mmio_spin_ns(ONE_FRAME_NS);
    for (uint32_t i = 0; i < PIXEL_CLOCKS; i++) {
        (void)crg_disable_clock(CRG_VOUT, pixel_clocks[i]);
    }
    inno_hdmi_power_down();
    display.frozen = true;
    return pixel_clocks_gated() && !a_vsync_comes() ? KERR_OK : KERR_IO;
}

/* The scanout starts on the console's picture; a card client's, shown while
 * no monitor was there, takes its place at the first vsync. */
static void show_what_was_asked_for(void) {
    if (display.shown != 0 && display.shown != display.fb) {
        (void)dc8200_flip_with_stride(display.shown, display.shown_stride);
    }
}

bool display_jh7110_virtual(void) {
    return display.up && display.frozen && !dark_without_monitor;
}

/* Shows again: the pixel clocks on the divider, as the start leaves them,
 * then the transmitter, its clock and the picture. */
static int thaw(void) {
    int rc = switch_the_pixel_clock(PIX0_FROM_DIVIDER);
    rc = rc != KERR_OK ? rc : enable_clocks(CRG_VOUT, pixel_clocks + 1, PIXEL_CLOCKS - 1u);
    rc = rc != KERR_OK ? rc : show_on_the_monitor(RATE_PERIODS_ON_THAW);
    display.frozen = rc != KERR_OK;
    if (!display.frozen) {
        show_what_was_asked_for();
        display_vsync_hold(false);
    }
    return rc;
}

/* A boot without a monitor: powered and clocked, then frozen until one is
 * plugged in. */
static int wait_for_a_monitor(void) {
    int rc = freeze();
    (void)display_vsync_start(display.mode); /* armed for the monitor that may come, */
    display_vsync_hold(true);                /* and held: the timer makes the vsyncs till then */
    display.up = true;
    status.result = rc;
    kprintf("display: no monitor; frozen, pixel clocks %s, until one is plugged in: %s\n",
            rc == KERR_OK ? "gated" : "NOT all gated",
            dark_without_monitor ? "dark" : "the virtual output stands in");
    return KERR_OK;
}

/* A monitor came: shown again, or counted as a failed thaw (frozen again,
 * and the next plug tries anew). */
/* Who is told a monitor came or went, after the hardware followed: the
 * composition root's (the programs on the display pause and resume, E2.13). */
static void (*monitor_listener)(bool present);

void display_jh7110_set_monitor_listener(void (*listener)(bool present)) {
    monitor_listener = listener;
}

static void tell_the_listener(bool present) {
    if (monitor_listener != NULL) {
        monitor_listener(present);
    }
}

static void on_plug(void) {
    display.plugs++;
    kprintf("display: a monitor was plugged in\n");
    if (thaw() != KERR_OK) {
        display.failed_thaws++;
        (void)freeze();
    }
    tell_the_listener(true); /* resumed even when the picture failed: paused for ever is worse */
}

static void on_unplug(void) {
    int rc = freeze();
    display.unplugs++;
    kprintf("display: the monitor was unplugged; frozen, pixel clocks %s: %s\n",
            rc == KERR_OK ? "gated" : "NOT all gated",
            dark_without_monitor ? "dark" : "the virtual output stands in");
    tell_the_listener(false);
}

int display_jh7110_pretend(bool present) {
    if (!display.up) {
        return KERR_NODEV;
    }
    if (present == !display.frozen) {
        return KERR_OK; /* already so */
    }
    if (present && !monitor_on_the_line()) {
        return KERR_NODEV; /* no monitor to show on */
    }
    kprintf("display: pretending the monitor was %s\n", present ? "plugged in" : "unplugged");
    (present ? on_plug : on_unplug)();
    return KERR_OK;
}

void display_jh7110_watch_hotplug(void) {
    enum hotplug_change change;
    if (!display.up) {
        return;
    }
    change = hotplug_step(&display.monitor, monitor_on_the_line());
    if (change == HOTPLUG_PLUGGED) {
        on_plug();
    } else if (change == HOTPLUG_UNPLUGGED) {
        on_unplug();
    }
}

/* One freeze and thaw, each proved. */
static bool one_cycle(void) {
    if (freeze() != KERR_OK) {
        kprintf("display: cycle: the freeze did not hold (gates %s)\n",
                pixel_clocks_gated() ? "closed" : "open");
        return false;
    }
    return thaw() == KERR_OK && !dc8200_underflow();
}

#define CYCLE_TEST_MAX 1000u /* ~0.2 s each: a typo must not hold the boot for hours */

int display_jh7110_cycle_test(uint32_t cycles) {
    uint32_t clean = 0;
    cycles = cycles > CYCLE_TEST_MAX ? CYCLE_TEST_MAX : cycles;
    if (!display.up || display.frozen) {
        kprintf("display: cycle test needs a monitor showing the picture\n");
        return KERR_NODEV;
    }
    for (uint32_t i = 0; i < cycles; i++) {
        clean += one_cycle() ? 1u : 0u;
    }
    kprintf("display: cycle test: %u of %u freeze-and-thaw cycles clean\n", clean, cycles);
    return clean == cycles ? KERR_OK : KERR_IO;
}

int display_jh7110_set_mode(const struct fdt *fdt, phys_t fb, uint32_t width, uint32_t height, uint32_t stride) {
    const struct display_timing *t = display_mode_cea(width, height);
    int rc;
    if (!status.tried) {
        return KERR_NODEV;
    }
    if (t == NULL) {
        return KERR_NOTSUP;
    }
    (void)freeze();
    display.fb = fb, display.bytes = (uint64_t)stride * height, display.stride = stride, display.mode = t;
    display.shown = fb, display.shown_stride = stride;
    status.width = width, status.height = height;
    rc = power_and_clock(fdt, t);
    if (rc != KERR_OK) {
        return rc;
    }
    (void)display_vsync_start(t); /* the frame's length as the new mode has it */
    display_vsync_hold(true);
    display.up = true;
    return display.monitor.present ? thaw() : KERR_OK;
}

int display_jh7110_restart(const struct fdt *fdt) {
    int rc;
    if (!display.up) {
        return KERR_NODEV;
    }
    rc = power_and_clock(fdt, display.mode);
    if (rc != KERR_OK) {
        return rc;
    }
    display.frozen = true; /* powered and clocked, nothing shown: as a start leaves it */
    (void)gpio_jh7110_set_input(0, PIN_HPD); /* a reboot left the pad as it found it */
    hotplug_init(&display.monitor, monitor_on_the_line());
    return display.monitor.present ? thaw() : freeze();
}

int display_jh7110_read_monitor(const struct fdt *fdt, struct edid_info *out) {
    uint8_t block[EDID_BLOCK_BYTES];
    int rc;
    (void)ccache_init(fdt);
    rc = power_and_clock(fdt, display_mode_cea(1920u, 1080u));
    rc = rc != KERR_OK ? rc : inno_hdmi_init(HDMI_BASE);
    if (rc != KERR_OK) {
        return rc;
    }
    if (!inno_hdmi_hotplug()) {
        return KERR_NODEV;
    }
    rc = inno_hdmi_read_edid(0, block);
    return rc != KERR_OK ? rc : display_edid_parse(block, out);
}

int display_jh7110_start(const struct fdt *fdt, phys_t fb, uint32_t width, uint32_t height,
                         uint32_t stride) {
    const struct display_timing *t = display_mode_cea(width, height);
    uint64_t bytes = (uint64_t)stride * height;
    int rc;
    if (t == NULL) {
        kprintf("display: %ux%u is not a mode the transmitter has settings for\n", width, height);
        return KERR_NOTSUP;
    }
    status = (struct display_status){.tried = true, .width = width, .height = height};
    display = (struct scanout){.fb = fb, .bytes = bytes, .stride = stride, .shown = fb, .shown_stride = stride, .mode = t};
    hotplug_init(&display.monitor, report_the_starting_state(fdt));
    (void)ccache_init(fdt);
    rc = power_and_clock(fdt, t);
    rc = rc != KERR_OK ? rc : inno_hdmi_init(HDMI_BASE);
    if (rc == KERR_OK && !display.monitor.present) {
        return wait_for_a_monitor();
    }
    rc = rc != KERR_OK ? rc : show_on_the_monitor(RATE_PERIODS);
    status.result = rc;
    display.up = rc == KERR_OK;
    if (display.up) {
        kprintf("display: HDMI is up, vsync interrupt %s — whether a picture shows needs someone "
                "at the monitor\n",
                display_vsync_start(t) == KERR_OK ? "armed" : "NOT armed");
    }
    return rc;
}

void display_jh7110_refresh_range(uint64_t offset, uint64_t bytes) {
    static bool said;
    uint64_t from;
    if (!display.up || display.frozen || offset >= display.bytes || bytes == 0) {
        return;
    }
    bytes = bytes > display.bytes - offset ? display.bytes - offset : bytes;
    from = timer_ns();
    (void)ccache_flush_range(display.fb + offset, bytes);
    display.last_refresh_us = (timer_ns() - from) / 1000u;
    display.refreshes++;
    if (!said && bytes < display.bytes) {
        said = true;
        kprintf("display: dirty rectangles in use; the first flushed %llu of %llu bytes in %llu us\n",
                (unsigned long long)bytes, (unsigned long long)display.bytes,
                (unsigned long long)display.last_refresh_us);
    }
}

void display_jh7110_refresh(void) {
    display_jh7110_refresh_range(0, display.bytes);
}

void display_jh7110_refresh_stats(uint64_t *count, uint64_t *last_us) {
    *count = display.refreshes;
    *last_us = display.last_refresh_us;
}

/* One line of `/proc/display`, kept inside `room`: kfmt_snprintf answers
 * the length the whole line would have had. */
static uint32_t status_line(char *out, uint32_t room, const char *name, const char *value) {
    size_t n = room == 0u ? 0u : kfmt_snprintf(out, room, "%s: %s\n", name, value);
    return n < room ? (uint32_t)n : (room == 0u ? 0u : room - 1u);
}

static uint32_t status_number(char *out, uint32_t room, const char *name, uint32_t value) {
    char text[12];
    (void)kfmt_snprintf(text, sizeof text, "%u", value);
    return status_line(out, room, name, text);
}

int display_jh7110_flip_test(phys_t copy, uint32_t flips, uint64_t start_ns) {
    if (!display.up || display.frozen) {
        return KERR_NODEV;
    }
    return display_vsync_flip_test(display.fb, copy, flips, start_ns);
}

/* `vsync_last_us`: when the last vsync was, on the clock programs read as CLOCK_MONOTONIC. With
 * `refresh_mhz` it says where the beam is at any moment: a display server that copies into the
 * frame the controller scans starts its copy behind a vsync and keeps ahead of the beam. */
static uint32_t vsync_last(char *out, uint32_t room, uint64_t last_ns) {
    char text[24];
    (void)kfmt_snprintf(text, sizeof text, "%llu", (unsigned long long)(last_ns / 1000u));
    return status_line(out, room, "vsync_last_us", text);
}

/* The vsync half of `/proc/display`: frames and flips since the last count
 * was started (the boot, or a flip test). */
static uint32_t vsync_status(char *out, uint32_t room) {
    struct vsync_book b;
    uint32_t at;
    display_vsync_book(&b);
    at = status_number(out, room, "vsyncs", (uint32_t)b.vsyncs);
    at += status_number(out + at, room - at, "vsyncs_lost", (uint32_t)b.lost);
    at += status_number(out + at, room - at, "flips", (uint32_t)b.flips);
    at += status_number(out + at, room - at, "flips_taken", (uint32_t)b.taken);
    at += status_number(out + at, room - at, "flips_late", (uint32_t)b.late);
    at += status_number(out + at, room - at, "vsync_gap_min_us", (uint32_t)(b.shortest_ns / 1000u));
    at += status_number(out + at, room - at, "vsync_gap_max_us", (uint32_t)(b.longest_ns / 1000u));
    return at + vsync_last(out + at, room - at, b.last_ns);
}

/* The hot-plug half of `/proc/display`. */
static uint32_t hotplug_status(char *out, uint32_t room) {
    uint32_t at = status_line(out, room, "monitor", display.monitor.present ? "present" : "absent");
    at += status_line(out + at, room - at, "pixel_clocks", pixel_clocks_gated() ? "gated" : "running");
    at += status_number(out + at, room - at, "plugs", display.plugs);
    at += status_number(out + at, room - at, "unplugs", display.unplugs);
    return at + status_number(out + at, room - at, "failed_thaws", display.failed_thaws);
}

uint32_t display_jh7110_status(char *out, uint32_t room) {
    char mode[24];
    uint32_t at;
    (void)kfmt_snprintf(mode, sizeof mode, "%ux%u", status.width, status.height);
    at = status_line(out, room, "state",
                     display.frozen ? "frozen" : display.up ? "up" : status.tried ? "failed" : "off");
    at += status_line(out + at, room - at, "output",
                      display_jh7110_virtual() ? "virtual" : display.up && !display.frozen ? "hdmi" : "none");
    if (!status.tried) {
        return at;
    }
    at += status_line(out + at, room - at, "mode", mode);
    at += status_line(out + at, room - at, "pixel_clock", pixel_clock_name());
    at += status_line(out + at, room - at, "fell_back_to_divider", status.fell_back ? "yes" : "no");
    at += status_number(out + at, room - at, "refresh_mhz", status.refresh_mhz);
    at += status_number(out + at, room - at, "expected_mhz", status.expected_mhz);
    at += status_line(out + at, room - at, "underflow",
                      display.up && !display.frozen && dc8200_underflow() ? "yes" : "no");
    at += hotplug_status(out + at, room - at);
    at += status_line(out + at, room - at, "showing",
                      !display.up || (display.frozen && !display_jh7110_virtual()) ? "nothing"
                      : display.shown == display.fb                                 ? "the console"
                                                                                    : "a program's picture");
    return at + vsync_status(out + at, room - at);
}

/* The modes the transmitter has settings for, the monitor's preferred one
 * first (without an EDID, the one showing). */
static void list_the_modes(struct kms_card *out, const struct display_timing *first) {
    static const uint16_t sizes[2][2] = {{1920u, 1080u}, {1280u, 720u}};
    if (first != NULL) {
        out->modes[out->nmodes++] = *first;
    }
    for (uint32_t i = 0; i < 2u; i++) {
        const struct display_timing *t = display_mode_cea(sizes[i][0], sizes[i][1]);
        if (t != NULL && t != first) {
            out->modes[out->nmodes++] = *t;
        }
    }
}

void display_jh7110_kms_card(struct kms_card *out) {
    const struct display_timing *preferred = monitor_edid.valid ? display_mode_for_monitor(&monitor_edid.info) : NULL;
    *out = (struct kms_card){0};
    out->connected = display.monitor.present || display_jh7110_virtual();
    out->lit = display.up && (!display.frozen || display_jh7110_virtual());
    out->enabled = out->lit;
    out->plane_fb = out->lit ? KMS_ID_CONSOLE_FB : 0u;
    if (display.mode != NULL) {
        out->current = *display.mode;
        out->fb_width = display.mode->hactive;
        out->fb_height = display.mode->vactive;
        out->fb_pitch = display.stride;
    }
    list_the_modes(out, preferred != NULL ? preferred : display.mode);
    out->has_edid = monitor_edid.valid;
    for (uint32_t i = 0; out->has_edid && i < EDID_BLOCK_BYTES && i < KMS_EDID_BYTES; i++) {
        out->edid[i] = monitor_edid.block[i];
    }
}

/* The virtual output's flip: nothing to write; the same pictures refused as
 * the controller refuses. */
static int remember_only(phys_t fb) {
    return (fb >> 32) != 0 ? KERR_RANGE : KERR_OK;
}

int display_jh7110_show(phys_t fb, uint32_t stride) {
    int rc = KERR_NODEV;
    if (display_jh7110_virtual()) {
        rc = remember_only(fb);
    } else if (display.up && !display.frozen) {
        rc = dc8200_flip_with_stride(fb, stride);
    }
    if (rc == KERR_OK) {
        display.shown = fb, display.shown_stride = stride;
        display_vsync_note_flip();
    }
    return rc;
}

void display_jh7110_console(phys_t *fb, uint32_t *stride) {
    *fb = display.fb;
    *stride = display.stride;
}

bool display_jh7110_flip_pending(void) {
    return display.up && !display.frozen && dc8200_commit_pending();
}

void display_jh7110_vsyncs(uint64_t *count, uint64_t *last_ns) {
    struct vsync_book b;
    display_vsync_book(&b);
    *count = b.vsyncs;
    *last_ns = b.last_ns;
}
