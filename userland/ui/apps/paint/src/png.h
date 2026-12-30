/* png — a picture written as a PNG file (plan E5.2: pictures saved). The
 * repository's stb has the reader only (stb_image, behind picture.h), so the
 * writer is here: 8 bits a channel, red green blue, no filter, and the zlib
 * stream made of stored blocks — nothing is compressed, so a file is a
 * little over three bytes a pixel, and every reader takes it. The check sums
 * are the real ones (CRC-32 of each chunk, Adler-32 of the pixels).
 *
 * A picture is opaque: a pixel's alpha is not written. */
#ifndef RIO_PAINT_PNG_H
#define RIO_PAINT_PNG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define PNG_SIDE_MAX 8192 /* as picture.h reads back at the most (with PNG_PIXELS_MAX) */
#define PNG_PIXELS_MAX (16u << 20)

/* The CRC-32 of PNG and zlib (polynomial 0xedb88320) of `n` bytes, carried on from `crc`: 0 to begin. */
uint32_t png_crc32(uint32_t crc, const uint8_t *bytes, size_t n);

/* zlib's Adler-32 of `n` bytes, carried on from `adler`: 1 to begin. */
uint32_t png_adler32(uint32_t adler, const uint8_t *bytes, size_t n);

/* How long the file of a width x height picture is; 0 for a size that is not written. */
size_t png_size(int32_t width, int32_t height);

/* The picture as a PNG file's bytes, *n of them, from malloc (the caller
 * frees). NULL, with *n 0, for a picture with no pixels, wider or higher
 * than PNG_SIDE_MAX, of more than PNG_PIXELS_MAX pixels, or with no memory. */
uint8_t *png_encode(const struct canvas *picture, size_t *n);

/* The picture written as the file at `path`: beside it under another name
 * first, then put in its place, so that a write that fails leaves the file
 * that was there whole. 0, or -1 with errno. */
int png_save(const struct canvas *picture, const char *path);

/* Whether a file's name ends in ".png", in either case. */
bool png_is_named(const char *path);

/* ".png" put after a name that does not end in it. False, with the name left alone, when `room` bytes do not hold it. */
bool png_name(char *path, size_t room);

#endif
