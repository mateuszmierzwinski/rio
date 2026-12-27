/* display_vsync — the display's vsync interrupt, and changing the picture at
 * a vsync (plan E2.6).
 *
 * DC8200 raises display 0's vsync on PLIC source 95. The handler counts the
 * frames in a `vsync_book` and, when a flip waits, judges whether the
 * controller took it: the plane's commit bit is set with the new address and
 * is gone at the next vsync if it was latched.
 *
 * The handler owns the controller's acknowledge register while it is
 * armed. Code that polls vsyncs itself (the rate measurement, a freeze)
 * holds the interrupt first and lets it go after; the book then forgets the
 * gap, which is not a loss.
 */
#ifndef MINIKERN_DRIVERS_DISPLAY_VSYNC_H
#define MINIKERN_DRIVERS_DISPLAY_VSYNC_H

#include <stdbool.h>
#include <stdint.h>

#include "core/display_mode.h"
#include "core/types.h"
#include "core/vsync_book.h"

/* Arms the interrupt for a display now scanning out `t`. KERR_EXIST if the
 * source has another handler. */
int display_vsync_start(const struct display_timing *t);

/* Holds the interrupt (true) while someone polls vsyncs, or lets it go
 * (false). Nothing before the start. */
void display_vsync_hold(bool hold);

/* A vsync of the virtual output, made by a timer while no monitor shows the
 * picture (kernel/virtualvsync.h): counted as the controller's are, and a
 * flip in waiting is taken by it. Only while the interrupt is held (the
 * controller is stopped then, and nothing else writes the book); with the
 * kernel lock. */
void display_vsync_virtual(uint64_t now_ns);

/* How long the mode's frame lasts; 0 before the start. */
uint64_t display_vsync_period_ns(void);

/* The counts so far. */
void display_vsync_book(struct vsync_book *out);

/* A flip was just written (a program's, through the display card): the next
 * vsync judges it — taken if the controller cleared the commit by then, late
 * if not (`flips_taken`, `flips_late` in /proc/display). Called after the
 * write; a vsync between the two judges the flip one frame later. */
void display_vsync_note_flip(void);


/* `minikern.hdmiflip=<n>`: n flips, one a vsync, between the frame at `fb`
 * and `copy`, a picture of the same size (the same picture, so a watcher sees
 * nothing), judged by the book; the plane goes back to `fb` at the end. The
 * first flip waits for the timer to pass `start_ns` (`minikern.hdmiflipat`).
 * KERR_RANGE for either above 4 GiB, KERR_BUSY while one runs, KERR_NODEV
 * with the interrupt not armed or held. */
int display_vsync_flip_test(phys_t fb, phys_t copy, uint32_t flips, uint64_t start_ns);

/* From the display's beat: says once how a finished test went. */
void display_vsync_report(void);

#endif
