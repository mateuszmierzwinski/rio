/* bootlogo — the boot screen: the RIO mark, one line of text, and a thin
 * round-ended bar that fills with the boot's progress, or in which a pill
 * runs back and forth when there is none to tell (plan E2.14).
 *
 * Matt's wish, 2026-12-20, was a tribute to the boot screen of Windows 2000;
 * since 2026-12-23 it is the desktop's own look: a soft gradient ground, the
 * logo printed on it, a modern bar. Pure, so it is host-tested and so the
 * picture a host renders is the one the board shows: it draws into an
 * XRGB8888 frame the caller owns, and allocates nothing.
 *
 * Everything is laid out from the frame's height, so 1080p and 720p are the
 * same picture at two sizes. The letters are geometry, and the bar's edges
 * are sampled 4×4 per pixel for smooth edges, in integers only.
 */
#ifndef MINIKERN_CORE_BOOTLOGO_H
#define MINIKERN_CORE_BOOTLOGO_H

#include <stdbool.h>
#include <stdint.h>

/* A frame to draw into: `stride` pixels from one line to the next. */
struct bootlogo_frame {
    uint32_t *pixels;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
};

/* Frames for one sweep of the blocks from one end of the bar to the other;
 * a whole back-and-forth is twice this. At the display's 10 refreshes a
 * second, a sweep takes 2.4 s. */
#define BOOTLOGO_SWEEP_FRAMES 24u

/* The smallest frame the layout fits in. */
#define BOOTLOGO_MIN_WIDTH 320u
#define BOOTLOGO_MIN_HEIGHT 240u

/* The lines the bar occupies: what to flush after `bootlogo_draw_bar`. */
struct bootlogo_rows {
    uint32_t first;
    uint32_t count;
};

/* Draws the whole screen with the bar at `frame`. false, drawing nothing,
 * for a frame smaller than BOOTLOGO_MIN_WIDTH × BOOTLOGO_MIN_HEIGHT or with
 * a stride shorter than its width. */
bool bootlogo_draw(const struct bootlogo_frame *f, uint32_t frame);

/* The line under the bar: what the machine is doing. Set in Inter, as
 * pictures the kernel carries (bootlogo_words.c): it has no font. */
enum bootlogo_status { BOOTLOGO_STARTING, BOOTLOGO_RESTARTING, BOOTLOGO_SHUTTING_DOWN, BOOTLOGO_STATUSES };

/* The same screen with another status than "Starting up"; one that is none
 * leaves the line empty. The desktop says "Restarting" and "Shutting down"
 * with it, so the machine leaves as it came (Matt, 2026-12-23). */
bool bootlogo_draw_saying(const struct bootlogo_frame *f, uint32_t frame, enum bootlogo_status status);

/* All of the bar: bootlogo_draw_progress's `permille` when everything is done. */
#define BOOTLOGO_DONE 1000u

/* Redraws only the bar, filled from its left end to `permille` of its width
 * (more than BOOTLOGO_DONE is BOOTLOGO_DONE): the boot's real progress, not
 * a pill going back and forth. Says which lines changed, as below. */
struct bootlogo_rows bootlogo_draw_progress(const struct bootlogo_frame *f, uint32_t permille);

/* Redraws only the bar, at animation step `frame` (any number: it repeats
 * every 2 × BOOTLOGO_SWEEP_FRAMES), and says which lines changed. Zero lines
 * for a frame `bootlogo_draw` would refuse. */
struct bootlogo_rows bootlogo_draw_bar(const struct bootlogo_frame *f, uint32_t frame);

/* Where the leading block starts, in steps of the bar's travel, 0 at the left
 * end and BOOTLOGO_SWEEP_FRAMES at the right: a ping-pong over the frame
 * number. Pure arithmetic, exposed for its test. */
uint32_t bootlogo_bounce(uint32_t frame);

#endif
