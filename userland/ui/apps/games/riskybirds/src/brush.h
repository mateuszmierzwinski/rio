/* brush: the canvas's shapes as Risky Birds draws with them, counted. Each
 * call here is one or more of the toolkit's own (a fill, a fill over, a
 * rounded rectangle, a triangle, words, a copy); nothing touches a pixel
 * itself. The count is what a frame cost in drawing operations, for the
 * figures the program prints with -figures.
 *
 * A peak (a swell, a hill, a rock) is a large triangle, and the toolkit's
 * triangle tests sixteen samples of every pixel of its bounding box. So a
 * peak is drawn in bands: rectangles for its inside, and a thin triangle
 * for each slope of each band, whose boxes together are a small part of the
 * peak's. The same picture, for a fraction of the work. */
#ifndef RIO_GAMES_RISKYBIRDS_BRUSH_H
#define RIO_GAMES_RISKYBIRDS_BRUSH_H

#include <stdint.h>

#include "canvas.h"
#include "palette.h"
#include "text.h"

#define BRUSH_BAND_MOST 48    /* rows in a band of a peak, at the most */
#define BRUSH_BAND_LEAST 4
#define BRUSH_SLIVERS 1000    /* the pixels the boxes of one slope's thin triangles may cover, all bands together */

/* A peak standing on a level line: from `left` to `right` at `base`, its top at (`apex`, `top`). */
struct brush_peak {
    int32_t left, right, base;
    int32_t apex, top;
};

/* Drawing operations made since the program began. */
uint64_t brush_operations(void);

/* A palette's colour at an opacity, as the canvas takes it. */
canvas_color brush_colour(struct palette_rgb colour, uint8_t alpha);

void brush_fill(struct canvas *c, struct canvas_rect r, canvas_color colour);
void brush_over(struct canvas *c, struct canvas_rect r, canvas_color colour);
void brush_round(struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color colour);
void brush_triangle(struct canvas *c, const float xy[6], canvas_color colour);
void brush_copy(struct canvas *c, int32_t x, int32_t y, const struct canvas *from, struct canvas_rect part);
int32_t brush_text(struct canvas *c, const struct canvas_font *font, int32_t x, int32_t y, float px, const char *words,
                   canvas_color colour);

/* A round spot with its middle at (x, y). */
void brush_disc(struct canvas *c, int32_t x, int32_t y, int32_t radius, canvas_color colour);

/* The rows of one band of a peak `width` wide: so many that the boxes of a
 * slope's thin triangles cover about BRUSH_SLIVERS pixels in all (they cover
 * the width times a band's rows, whatever the height), within
 * BRUSH_BAND_LEAST and BRUSH_BAND_MOST. Wide low land gets thin bands, a
 * narrow swell thick ones. */
int32_t brush_band_rows(int32_t width);

/* How many bands a peak `height` rows high and `width` wide is drawn in; 0 for one of no height. */
int32_t brush_bands(int32_t height, int32_t width);

/* Where a slope that runs from `apex` at the top to `foot` at the base is,
 * `rows` below the top of a peak `height` high: a whole pixel, the foot
 * itself at the base and below. */
int32_t brush_slope_at(int32_t apex, int32_t foot, int32_t rows, int32_t height);

/* The peak, its left of the apex in one colour and its right in another.
 * Nothing for one of no height or no width. The apex stands between the
 * two feet. */
void brush_peak(struct canvas *c, const struct brush_peak *peak, canvas_color left, canvas_color right);

/* The same of the peak's rows from `from` below its top up to but not `to` only: a peak in more colours is drawn part by part. */
void brush_peak_part(struct canvas *c, const struct brush_peak *peak, int32_t from, int32_t to, canvas_color left,
                     canvas_color right);

#endif
