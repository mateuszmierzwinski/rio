/* layers — the picture an image editor works on (plan E5.3): a document of
 * width x height pixels made of layers, bottom first, and what they look
 * like together. No window, no file. Pure.
 *
 * **A layer's pixels are straight, not premultiplied: 0xAARRGGBB with the
 * colour as it is and the alpha beside it.** That is what a PNG file holds
 * and what a colour adjustment works on without losing anything; the
 * composite is premultiplied (canvas_rgba) only where it is drawn into a
 * window. Every layer is the document's size.
 *
 * **The limits**, which are also the native file's (rimg.h): a side of at
 * most DOC_SIDE_MAX, DOC_PIXELS_MAX pixels a layer (16 megapixels, what the
 * picture reader decodes at the most), DOC_LAYERS_MAX layers, and
 * DOC_TOTAL_PIXELS_MAX pixels in all layers together (256 MiB of them). */
#ifndef RIO_IMAGE_LAYERS_H
#define RIO_IMAGE_LAYERS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define DOC_SIDE_MAX 8192
#define DOC_PIXELS_MAX (16u << 20)
#define DOC_LAYERS_MAX 64u
#define DOC_TOTAL_PIXELS_MAX (64u << 20)
#define LAYER_NAME 32u /* a layer's name with its end */
#define LAYER_OPAQUE 100u

enum layer_blend { BLEND_NORMAL, BLEND_MULTIPLY, BLEND_SCREEN, BLENDS };

struct layer {
    uint32_t *px;     /* width x height of the document, straight 0xAARRGGBB, rows one after another */
    uint32_t opacity; /* 0 .. LAYER_OPAQUE, in hundredths */
    uint32_t blend;   /* an enum layer_blend */
    bool visible;
    char name[LAYER_NAME];
};

struct document {
    int32_t width, height;
    struct layer layer[DOC_LAYERS_MAX]; /* bottom first */
    uint32_t count, active;
};

/* ── one pixel ─────────────────────────────────────────────────────────── */

/* An alpha (0..255) at an opacity in hundredths, rounded. */
uint32_t layer_alpha_at(uint32_t alpha, uint32_t opacity);

/* The colour of `src` put on `below` with `alpha` (0..255, which stands in
 * for src's own alpha byte) in a blend mode; all straight, and so is the
 * result. Where both are see-through the result is 0. Where `below` is
 * see-through a blend mode has nothing to blend with and the colour is
 * src's. Each division is rounded to the nearest. */
uint32_t layer_mix(uint32_t below, uint32_t src, uint32_t alpha, uint32_t blend);

/* A premultiplied pixel (a canvas's, a decoded picture's) as a straight one:
 * each colour divided by the alpha, rounded, 255 at the most; 0 where the
 * alpha is 0. The other way is canvas_rgba. */
uint32_t layer_straight(uint32_t premultiplied);

/* A blend mode's name ("Multiply"); "" for what is none. */
const char *layer_blend_name(uint32_t blend);

/* ── the document ──────────────────────────────────────────────────────── */

/* Whether a document of this size with that many layers is within the limits. */
bool doc_size_allowed(int32_t width, int32_t height, uint32_t layers);

/* How many pixels a layer has. */
size_t doc_pixels(const struct document *d);

/* An empty document of this size (no layer yet); false, and no size, outside the limits. Nothing is freed. */
bool doc_begin(struct document *d, int32_t width, int32_t height);

/* A layer put in at place `at` (0: the bottom; count: the top), named, fully
 * opaque, visible, Normal, and made the active one. `px` are its pixels,
 * given away (from malloc, the document's size); NULL asks for a see-through
 * layer. False, with `px` freed, when the limits or memory do not allow it. */
bool doc_insert(struct document *d, uint32_t at, const char *name, uint32_t *px);

/* A see-through layer above the active one (the first of an empty document). */
bool doc_add(struct document *d, const char *name);

/* A copy of the active layer above it, " copy" after its name. */
bool doc_duplicate(struct document *d);

/* The active layer taken out; the one under it becomes active. False for the last layer there is. */
bool doc_delete(struct document *d);

/* The active layer moved one place up or down. False at the end. */
bool doc_raise(struct document *d);
bool doc_lower(struct document *d);

/* The active layer put onto the one under it, with its opacity and blend
 * mode, and taken out; the lower one keeps its own name, opacity and mode.
 * False for the bottom layer. */
bool doc_merge_down(struct document *d);

/* All the layers made one named "Background": what is seen. False with no memory, the document as it was. */
bool doc_flatten(struct document *d);

/* What is seen of the document in `r` (clipped to it), straight, into `out`,
 * which is the document's size: the visible layers bottom to top, each at
 * its opacity in its mode. Pixels outside `r` are left alone. */
void doc_composite(const struct document *d, struct canvas_rect r, uint32_t *out);

/* The part of `r` inside a width x height picture; no width or height when none. */
struct canvas_rect doc_clip(int32_t width, int32_t height, struct canvas_rect r);

/* A copy with pixels of its own. False with no memory: `to` is then empty. Nothing of `to` is freed first. */
bool doc_copy(struct document *to, const struct document *from);

/* Every layer freed; the document is empty and has no size. */
void doc_end(struct document *d);

#endif
