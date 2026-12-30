/* transform — a picture turned, mirrored, scaled and given another size
 * (plan E5.3, the Image menu), with no window. First for one layer's pixels,
 * then for a whole document, where either every layer is changed or, with
 * no memory or a size past the limits (layers.h), none is. Pure.
 *
 * Pixels are straight 0xAARRGGBB. Scaling smoothly weighs each colour by its
 * alpha, so a see-through pixel's hidden colour never bleeds into an edge. */
#ifndef RIO_IMAGE_TRANSFORM_H
#define RIO_IMAGE_TRANSFORM_H

#include <stdbool.h>
#include <stdint.h>

#include "layers.h"

enum transform_kind { TRANSFORM_TURN, TRANSFORM_SCALE, TRANSFORM_RESIZE };
enum transform_turn { TURN_RIGHT, TURN_LEFT, TURN_HALF }; /* 90 degrees clockwise, 90 the other way, 180 */

/* One change of a picture's size or direction. `width` and `height` are the
 * size after it for a scale and a resize (a turn's follow from the picture). */
struct transform {
    enum transform_kind kind;
    enum transform_turn turn;
    int32_t width, height;
    bool smooth;      /* a scale: bilinear, not the nearest pixel */
    int32_t x, y;     /* a resize: where the old picture's corner goes in the new one (below 0 crops) */
};

/* The size a width x height picture has after the change. */
void transform_size(const struct transform *t, int32_t *width, int32_t *height);

/* A width x height picture changed, as pixels of its own from malloc (NULL
 * with no memory, or for a size that is none). A scale takes the nearest
 * pixel to each new pixel's centre, or with `smooth` the four around it by
 * their distance; a resize leaves what the old picture does not reach
 * see-through. */
uint32_t *transform_made(const uint32_t *px, int32_t width, int32_t height, const struct transform *t);

/* The picture mirrored in place: left to right, or with `upside_down` top to bottom. */
void transform_flip(uint32_t *px, int32_t width, int32_t height, bool upside_down);

/* Every layer changed and the document given its new size; false, with the document untouched, when it cannot be. */
bool transform_document(struct document *d, const struct transform *t);

/* Every layer mirrored. */
void transform_flip_document(struct document *d, bool upside_down);

#endif
