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

#endif
