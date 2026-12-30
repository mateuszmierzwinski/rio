/* pngout — a picture with its alpha written as a PNG file's bytes (plan
 * E5.3: saved in common formats). Paint's writer (png.h) leaves alpha out,
 * and its chunk and stream helpers are its own; this one writes colour type
 * 6 (red, green, blue, alpha, 8 bits each, straight as PNG wants it) the
 * same plain way — no filter, the zlib stream as stored blocks, nothing
 * compressed — and takes the two check sums from Paint's png.h. Pure. */
#ifndef RIO_IMAGE_PNGOUT_H
#define RIO_IMAGE_PNGOUT_H

#include <stddef.h>
#include <stdint.h>

/* How long the file of a width x height picture is; 0 for a size that is
 * not written (none, a side over PNG_SIDE_MAX, more than PNG_PIXELS_MAX). */
size_t pngout_size(int32_t width, int32_t height);

/* Straight 0xAARRGGBB pixels, rows one after another, as a PNG file's bytes:
 * *n of them, from malloc (the caller frees). NULL, with *n 0, for a size
 * that is not written or no memory. */
uint8_t *pngout_encode(const uint32_t *px, int32_t width, int32_t height, size_t *n);

#endif
