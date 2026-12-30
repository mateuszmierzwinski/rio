/* picture — a picture file decoded into a canvas: the wallpaper somebody
 * chose (plan E4.13), for the desktop and for System Settings' previews. PNG
 * and JPEG, by stb_image (third_party/c/stb).
 *
 * The file is whoever's it is and so is what it says of itself: it is read
 * whole only up to PICTURE_FILE_MAX, its size is asked before it is decoded,
 * and one wider or higher than PICTURE_SIDE_MAX, or with more pixels than
 * PICTURE_PIXELS_MAX, is refused: a picture is not allowed to ask for more
 * memory than a screen could ever want. */
#ifndef RIO_CANVAS_PICTURE_H
#define RIO_CANVAS_PICTURE_H

#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define PICTURE_FILE_MAX (32u << 20)
#define PICTURE_SIDE_MAX 8192
#define PICTURE_PIXELS_MAX (16u << 20) /* 16 megapixels: twice a 4K screen */

/* The bytes of an encoded picture as an opaque canvas (out->px from malloc:
 * the caller frees it). 0, or -1: not a PNG or JPEG, damaged, too large, or
 * no memory. Nothing is read past `n`. */
int picture_decode(const uint8_t *bytes, size_t n, struct canvas *out);

/* The file at `path` read and decoded the same way. */
int picture_load(const char *path, struct canvas *out);

/* The same with the picture's own alpha kept, its colours multiplied by it
 * as a canvas draws them over others: an icon with nothing around its shape
 * (a program's own, 2026-12-29: decoded opaque, it stood on a white square). */
int picture_decode_see_through(const uint8_t *bytes, size_t n, struct canvas *out);
int picture_load_see_through(const char *path, struct canvas *out);

#endif
