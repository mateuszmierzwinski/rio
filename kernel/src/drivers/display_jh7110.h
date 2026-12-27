/* The JH7110's display path brought up from nothing: `/dev/fb0` on HDMI.
 *
 * The firmware leaves the whole VOUT domain off and the tree describes
 * none of it, so this does every step itself, in the order the working
 * implementations use (docs/DISPLAY.md §6), and **each step proves itself
 * with something it can read back** — the board's screen is not in the
 * test loop, so a step that cannot show it worked is a step that did not:
 *
 *   1. the monitor's hot-plug line (GPIO 15) and the HDMI rails (PMIC
 *      register 0x11, read only);
 *   2. the DDC and hot-plug pins given to the transmitter;
 *   3. the VOUT power domain on — the PMU reports it;
 *   4. the system clocks feeding VOUT and the VOUT clock generator's own,
 *      their resets released — the display controller then reads its
 *      revision, 0x5720, instead of 0;
 *   5. the transmitter's PLLs locked, and the monitor's EDID read; the
 *      controller's pixel clock then taken from the transmitter's PLL;
 *   6. the framebuffer flushed from the L2 and scanned out — 30 frames
 *      timed by the controller's vsync, at the mode's rate, and the plane
 *      does not underflow.
 *
 * What only a person can confirm — a picture on the monitor — is reported
 * as such. Without a monitor the display is started frozen, and the
 * hot-plug watcher shows the picture when one is plugged in (E2.11).
 *
 * **The virtual output** (Matt, 2026-12-26): frozen is a state of the
 * hardware, not of the display. With no monitor the display card stays lit
 * and connected in the mode it has, a shown picture is remembered instead
 * of written to the controller, vsyncs come from a timer
 * (kernel/virtualvsync.h) and programs draw on, so a desktop seen over the
 * network needs no monitor, at boot or after the cable is pulled. A monitor
 * plugged in is shown the picture of that moment.
 * `display_jh7110_dark_without_monitor(true)` is the way it was: dark, and
 * the card unlit.
 */
#ifndef MINIKERN_DRIVERS_DISPLAY_JH7110_H
#define MINIKERN_DRIVERS_DISPLAY_JH7110_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"
#include "core/kms.h"
#include "core/types.h"

/* Powers and clocks the display side and reads the monitor's EDID, before
 * any framebuffer exists — what `minikern.hdmi=auto` chooses a mode from.
 * KERR_NODEV when nothing pulls the hot-plug line. */
struct edid_info;
int display_jh7110_read_monitor(const struct fdt *fdt, struct edid_info *out);

/* Brings HDMI up with the framebuffer at `fb` (`width` x `height`, a CEA
 * mode, `stride` bytes a line) as its picture. Logs every step and its
 * evidence; returns the first step's failure. */
int display_jh7110_start(const struct fdt *fdt, phys_t fb, uint32_t width, uint32_t height,
                         uint32_t stride);

/* `minikern.hdmiclk=divider`: the controller's pixel clock stays PLL2's
 * divider instead of the transmitter's PLL. Call before the start. */
void display_jh7110_pixel_clock_from_divider(bool on);

/* `minikern.unplugdark`: no virtual output; without a monitor the card is
 * unlit and takes no picture, as before 2026-12-26. Call before the start. */
void display_jh7110_dark_without_monitor(bool on);

/* `minikern.nomonitor`: the hot-plug line is read as low whatever it says, to
 * prove a boot with nothing plugged in. Call before the start. */
void display_jh7110_ignore_the_monitor(bool on);

/* Whether the virtual output stands in now: up, shown on no monitor, and not
 * told to stay dark. */
bool display_jh7110_virtual(void);

/* Writes the framebuffer back from the L2 so the controller sees what was
 * drawn. Called from the housekeeping beat while HDMI is up. */
void display_jh7110_refresh(void);

/* The same for `bytes` of the frame from `offset`: what changed, when a
 * program says so (`MINIKERN_FBIO_DIRTY`). */
void display_jh7110_refresh_range(uint64_t offset, uint64_t bytes);

/* The hot-plug watcher, on the display's refresh beat: a monitor plugged in
 * thaws the display (the transmitter's PLLs, the pixel clock, the picture);
 * one unplugged freezes it — the controller stopped, its pixel clocks gated
 * and the transmitter powered down — and the framebuffer keeps what
 * programs draw. A change is taken after HOTPLUG_STREAK readings agree. */
void display_jh7110_watch_hotplug(void);

/* Told after each monitor change the hardware has followed, real or pretended. */
void display_jh7110_set_monitor_listener(void (*listener)(bool present));

/* For tests: does what an unplug (present false) or a plug does, without the
 * cable. The hot-plug line is not believed changed, so a real change still
 * counts; a pretended plug needs a monitor on the line. KERR_NODEV without a
 * display or, for a plug, a monitor. */
int display_jh7110_pretend(bool present);

/* Shows the picture at `fb` (below 4 GiB, the mode's size) from the next
 * vsync (E2.9); on the virtual output, remembered for the monitor that may
 * come and taken at the next timer's vsync. KERR_NODEV while the display is
 * not up, or dark. */
int display_jh7110_show(phys_t fb, uint32_t stride);

/* The console's picture (/dev/fb0), to show it again. */
void display_jh7110_console(phys_t *fb, uint32_t *stride);

/* Whether the last picture shown waits for its vsync still. */
bool display_jh7110_flip_pending(void);

/* The vsyncs so far, and when the last one was (monotonic ns). */
void display_jh7110_vsyncs(uint64_t *count, uint64_t *last_ns);

/* What the display is now, for the display card's requests (core/kms.h). */
void display_jh7110_kms_card(struct kms_card *out);

/* `minikern.hdmicycle=<n>`: n freezes and thaws in a row with a monitor
 * showing, each proved (the gates closed and no vsync while frozen; the
 * mode's rate and no underflow after). KERR_IO when any was not clean. */
int display_jh7110_cycle_test(uint32_t cycles);

/* `minikern.hdmiflip=<n>`: n flips, one a vsync, between the frame and
 * `copy`, judged by the vsync interrupt (`display_vsync_flip_test`).
 * KERR_NODEV with nothing shown. */
int display_jh7110_flip_test(phys_t copy, uint32_t flips, uint64_t start_ns);

/* The display as it was, after a restore (hibernation): its domain, clocks
 * and controller again, then shown if a monitor is there and frozen if not.
 * KERR_NODEV when it was never started. */
int display_jh7110_restart(const struct fdt *fdt);

/* The running output given another mode and frame: frozen, its clocks set
 * for the mode, shown again (or left frozen until a monitor comes). The
 * transmitter has settings for 1920x1080 and 1280x720 at 60 Hz: KERR_NOTSUP
 * for another, KERR_NODEV when the output was never started. */
int display_jh7110_set_mode(const struct fdt *fdt, phys_t fb, uint32_t width, uint32_t height, uint32_t stride);

/* `/proc/display`: what the last start found — the mode, where the pixel
 * clock comes from, the refresh rate measured against the expected one, and
 * whether the plane underflows now. "state: off" when nothing started it. */
uint32_t display_jh7110_status(char *out, uint32_t room);

/* How many refreshes ran, and the last one's cost in microseconds. */
void display_jh7110_refresh_stats(uint64_t *count, uint64_t *last_us);

#endif
