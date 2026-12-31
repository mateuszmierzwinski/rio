/* effects — the shapes and the glass of RIO's desktop (plan E4.2): rounded
 * rectangles with anti-aliased corners, soft shadows, a box blur, a bilinear
 * scale, frosting, and Matt's live lens glass (docs/gpu/display-server-draft.md
 * §8). All on canvas.h's premultiplied pixels, all clipped. */
#ifndef RIO_CANVAS_EFFECTS_H
#define RIO_CANVAS_EFFECTS_H

#include "canvas.h"

/* A rounded rectangle over the canvas; the radius is cut to half the shorter
 * side. Its corners are anti-aliased by the share of each pixel inside. */
void canvas_round_rect(struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color color);

/* A box blur of radius `radius` over r, `passes` times (three passes are close
 * to a Gaussian). Edges repeat their last pixel. 0 on success, -1 without
 * memory for a row. */
int canvas_blur(struct canvas *c, struct canvas_rect r, int32_t radius, int32_t passes);

/* src's rectangle `from` scaled into dst's `to`, bilinear, replacing what is
 * there (no blending). */
void canvas_scale(struct canvas *dst, struct canvas_rect to, const struct canvas *src, struct canvas_rect from);

/* The same, drawn over what is there. */
void canvas_scale_over(struct canvas *dst, struct canvas_rect to, const struct canvas *src, struct canvas_rect from);

/* Frosting: each pixel moved toward white by `whiten` / 255 and toward its own
 * grey by `grey` / 255, its alpha kept. */
void canvas_frost(struct canvas *c, struct canvas_rect r, uint8_t whiten, uint8_t grey);

/* A soft shadow of a rounded rectangle: the shape at r in `color`, blurred by
 * `blur` pixels, drawn over the canvas. A blur is smooth, so it is made at a
 * quarter of the size and scaled up (the lens's trick). 0, or -1 without memory. */
int canvas_shadow(struct canvas *c, struct canvas_rect r, int32_t radius, int32_t blur, canvas_color color);

/* A filled triangle over the canvas, its edges anti-aliased by 4 x 4 samples
 * a pixel. The corners may come in either winding. */
void canvas_triangle(struct canvas *c, const float xy[6], canvas_color color);

/* ── a BeOS window's shape: a tab above a body ───────────────────────────────
 * The tab holds the title at the window's top left; its right edge flares out
 * in an S down to the body's top, as a folder's tab does. Everything right of
 * that edge in the tab's rows is not the window: clear, and not the window's
 * to click. */
struct canvas_tab {
    int32_t width;  /* the tab at its top */
    int32_t height; /* the tab's rows; the body starts below */
    int32_t flare;  /* how much wider the tab is where it meets the body */
    int32_t corner; /* the radius of its top-right corner, which runs into the flare */
};

/* Where the tab's right edge is at height y (0 at the top), in pixels from
 * the window's left: one S-curve from `width - corner` at the top, level
 * with the tab's top there, to `width + flare` at the tab's foot, level with
 * the body's top there. */
float canvas_tab_edge(const struct canvas_tab *t, float y);

/* Whether pixel (x, y) of a window `width` x `height` is the window's: in the
 * body, or in the tab left of its edge (at the pixel's centre). The tab's top
 * left and the body's corners are not cut here: a click a pixel off a rounded
 * corner still lands. */
bool canvas_tab_contains(const struct canvas_tab *t, int32_t width, int32_t height, int32_t x, int32_t y);

/* c (the window's size) cut to its shape: the tab's rows cleared right of the
 * edge, anti-aliased by four sub-rows a row (so the edge's nearly level
 * stretches do not step); the tab's top left and the body's other three
 * corners rounded by `radius`; the body's top left meets the tab and stays
 * square. */
void canvas_tab_shape(struct canvas *c, const struct canvas_tab *t, int32_t radius);

/* The soft shadow of a tabbed window of size w x h placed at (x, y): as
 * canvas_shadow, but of the window's shape, so nothing darkens beside the tab. */
int canvas_tab_shadow(struct canvas *c, int32_t x, int32_t y, int32_t w, int32_t h, const struct canvas_tab *t,
                      int32_t radius, int32_t blur, canvas_color color);

/* ── the lens glass ───────────────────────────────────────────────────────── */

struct canvas_glass {
    int32_t patch;       /* the patch's long side, cut 1:1 from under the window: 64 */
    int32_t blur;        /* the blur as seen at the window's size, px: 20 */
    uint8_t whiten, grey; /* frosting */
};

#define CANVAS_GLASS_PATCH_MAX 256

/* The patch for a window at `window` over the picture `below`: cut from the
 * centre of the window's place, `g->patch` on its long side and the short side
 * in the window's proportion, blurred by the window-size blur scaled down to
 * the patch, frosted. `patch` must hold CANVAS_GLASS_PATCH_MAX squared pixels;
 * its width and height are set. -1 for a window of no size or no memory. */
int canvas_glass_patch(const struct canvas *below, struct canvas_rect window, const struct canvas_glass *g,
                       struct canvas *patch);

/* The rectangle the patch is cut from: centred on the window, `g->patch` on its
 * long side (clamped to 1..CANVAS_GLASS_PATCH_MAX), the short side in the
 * window's proportion. w 0 for a window of no size. */
struct canvas_rect canvas_glass_cut(struct canvas_rect window, const struct canvas_glass *g);

/* A cut patch made glass: blurred by the window-size blur scaled down to the
 * patch, then frosted. 0, or -1 without memory. */
int canvas_glass_finish(struct canvas *patch, struct canvas_rect window, const struct canvas_glass *g);

/* Corners outside a rounded rectangle of the canvas's own size cleared, the
 * edge pixels kept in proportion (as canvas_round_rect's). */
void canvas_round_corners(struct canvas *c, int32_t radius);

/* The same for the canvas's bottom left corner alone: a tab that stands in
 * a screen's top right corner has no other corner to round. */
void canvas_round_bottom_left(struct canvas *c, int32_t radius);

#endif
