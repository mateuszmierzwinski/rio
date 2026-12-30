/* tools — what an image editor's tools do to a layer's pixels (plan E5.3),
 * with no window: the brush's soft tip and its strokes, ink put on through
 * the selection, the bucket, the gradient, moving what is selected, cutting
 * it out and putting it back. Pure.
 *
 * **A stroke is two steps.** The tools first mark how much each pixel is
 * covered, 0..255, in a `cover` canvas of the document's size — the brush
 * here (tools_dab, tools_stroke), and the pencil, the line, the rectangle
 * and the ellipse with Paint's own draw.h, whose pen is given the colour 255.
 * tools_apply then makes the layer from what it was before the stroke
 * (`before`), the cover, the selection and the ink. So a stroke that crosses
 * itself is no darker there, and a shape dragged out is drawn again from the
 * same beginning each time.
 *
 * **Nothing is changed outside the selection or the layer**: every call clips
 * to both, and a point may be anywhere an int32_t reaches. */
#ifndef RIO_IMAGE_TOOLS_H
#define RIO_IMAGE_TOOLS_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "draw.h"
#include "select.h"

#define TOOLS_SIZE_MAX 200      /* a brush's widest; wider is taken as this, less than 1 as 1 */
#define TOOLS_DABS_MAX 65536    /* a stroke's dabs at the most: one longer than that is drawn up to there */
#define TOOLS_HARD 100u

/* The brush's tip: `size` pixels across, wholly covering out to `hardness`
 * hundredths of its radius and fading from there to nothing half a pixel
 * past its edge. */
struct tools_brush {
    int32_t size;
    uint32_t hardness;
};

/* What is put on: a straight colour at an opacity in hundredths; `erase`
 * takes the layer's own alpha away instead and uses no colour. */
struct tools_ink {
    uint32_t color;
    uint32_t opacity;
    bool erase;
};

/* The layer worked on: its pixels, what they were when the operation began
 * (the same size, never the same memory), and the selection. */
struct tools_target {
    uint32_t *px;
    const uint32_t *before;
    int32_t width, height;
    const struct selection *selection;
};

/* The tip put down once: each pixel's cover raised to the tip's there (never lowered). */
void tools_dab(struct canvas *cover, struct draw_point at, const struct tools_brush *brush);

/* The tip put down from a to b, an eighth of its size apart (a pixel at the least), both ends included. */
void tools_stroke(struct canvas *cover, struct draw_point a, struct draw_point b, const struct tools_brush *brush);

/* The part of a width x height layer a stroke or a shape between a and b can
 * have covered with a tip of this size: what to apply and show again. No
 * width when none of it is in the layer. */
struct canvas_rect tools_touched(int32_t width, int32_t height, struct draw_point a, struct draw_point b, int32_t size);

/* The layer's pixels in `r` made from `before`: where the cover and the
 * selection allow, the ink is put over (or the alpha taken away), as strong
 * as cover x the ink's own alpha x its opacity. Elsewhere in `r` the pixel is
 * what it was before. */
void tools_apply(const struct tools_target *t, const struct canvas *cover, struct canvas_rect r,
                 const struct tools_ink *ink);

/* The bucket: the area select_flood reaches from `at` in the layer as it
 * was, within the selection, given the ink. How many pixels were reached; 0
 * for a point outside the layer or the selection; -1 with no memory. */
int64_t tools_bucket(const struct tools_target *t, struct draw_point at, uint32_t tolerance,
                     const struct tools_ink *ink);

/* A colour `part` 256ths of the way from one straight colour to another, alpha too. */
uint32_t tools_between(uint32_t from, uint32_t to, uint32_t part);

/* A straight gradient over everything the selection covers: the ink's colour
 * at a and before it, `to` at b and past it, at the ink's opacity over what
 * was there. With a and b the same point it is all the ink's colour. */
void tools_gradient(const struct tools_target *t, struct draw_point a, struct draw_point b, uint32_t to,
                    const struct tools_ink *ink);

/* What the selection covers taken out of where it was and put over the rest
 * (dx, dy) further on; what leaves the layer is lost. The whole layer is
 * made again from `before`, so a drag calls this with the whole distance
 * each time. */
void tools_move(const struct tools_target *t, int32_t dx, int32_t dy);

/* What the selection covers made see-through. */
void tools_clear(const struct tools_target *t);

/* What the selection covers as pixels of their own (from malloc), the rest
 * of its area see-through; *area is where they were. NULL with no memory. */
uint32_t *tools_lifted(const struct tools_target *t, struct canvas_rect *area);

/* Pixels lifted from `area` put into a width x height layer at the same
 * place, replacing what is there; what lies outside the layer is left out. */
void tools_put(uint32_t *px, int32_t width, int32_t height, const uint32_t *lifted, struct canvas_rect area);

#endif
