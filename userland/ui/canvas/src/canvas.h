/* canvas — the CPU raster of RIO's desktop (plan E4.2, docs/gpu/desktop-plan.md).
 *
 * Pixels are 32-bit premultiplied ARGB, 0xAARRGGBB: in memory B, G, R, A, which
 * is what the display scans out as ARGB8888/XRGB8888. Premultiplied, because
 * composition is then one multiply-add a channel (OVER: d = s + d x (1 - sa)).
 * Every operation clips to the canvas: a rectangle partly or wholly outside
 * draws what is inside and nothing else, and one of no size draws nothing.
 *
 * The inner loops are plain C for -O3 -mcpu=sifive-u74, and each has its number
 * on the board (canvas_bench, refs/ui/). */
#ifndef RIO_CANVAS_H
#define RIO_CANVAS_H

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t canvas_color; /* premultiplied 0xAARRGGBB */

struct canvas {
    uint32_t *px;
    int32_t width, height;
    int32_t stride; /* pixels from one row to the next */
};

struct canvas_rect {
    int32_t x, y, w, h;
};

/* A colour from straight (not premultiplied) components. */
canvas_color canvas_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a);

/* The part of r inside the canvas; w or h 0 when none. */
struct canvas_rect canvas_clip(const struct canvas *c, struct canvas_rect r);

/* The pixel at (x, y), or 0 outside. */
uint32_t canvas_get(const struct canvas *c, int32_t x, int32_t y);

/* Every pixel of r set to the colour (no blending). */
void canvas_fill(struct canvas *c, struct canvas_rect r, canvas_color color);

/* The colour over every pixel of r. */
void canvas_fill_over(struct canvas *c, struct canvas_rect r, canvas_color color);

/* src's rectangle `from` drawn over dst at (x, y), its alpha times `opacity`
 * (255: as it is). Overlap of src and dst memory is not allowed. */
void canvas_draw(struct canvas *dst, int32_t x, int32_t y, const struct canvas *src, struct canvas_rect from,
                 uint8_t opacity);

/* src's rectangle `from` copied to dst at (x, y), replacing what is there: for
 * what is opaque (a wallpaper), where blending would only cost. Clipped as
 * canvas_draw is. */
void canvas_copy(struct canvas *dst, int32_t x, int32_t y, const struct canvas *src, struct canvas_rect from);

/* One premultiplied pixel over another. */
uint32_t canvas_over(uint32_t src, uint32_t dst);

/* x / 255, rounded, for x up to 255 x 255: the blend's divide. */
static inline uint32_t canvas_div255(uint32_t x) {
    x += 128u;
    return (x + (x >> 8)) >> 8;
}

#endif
