/* rimg — the image editor's own file (plan E5.3): a document with all its
 * layers, kept without loss. No window; rimg_encode and rimg_decode touch no
 * file either (fileio.h reads and writes the bytes).
 *
 * **The file, version 1.** Every number is little-endian.
 *
 *   header, 32 bytes
 *      0  "RIMG"
 *      4  u32 version (1)
 *      8  u32 width      12  u32 height     (pixels; the limits are layers.h's)
 *     16  u32 layers     20  u32 active     (1..64; the active one's place, bottom = 0)
 *     24  u32 0 (kept for later)
 *     28  u32 CRC-32 of the 28 bytes before it and of all the layer entries
 *   layer entries, 64 bytes each, bottom layer first, straight after the header
 *      0  u32 opacity (0..100)       4  u32 blend (0 Normal, 1 Multiply, 2 Screen)
 *      8  u32 flags (bit 0: visible; the others 0)
 *     12  u32 encoding (0 raw, 1 runs)
 *     16  u64 offset of its pixels from the file's start   24  u64 their length in bytes
 *     32  the name, 32 bytes, ended and filled with 0
 *   pixels, anywhere after the entries
 *      raw:  width x height pixels, rows top first, each a u32 0xAARRGGBB, straight alpha
 *      runs: one control byte c, then: c < 128, c + 1 pixels as they are;
 *            c >= 128, one pixel that stands for c - 126 of them (2..129).
 *            The runs give exactly width x height pixels and use exactly the length.
 *
 * **The file is whoever's it is.** rimg_decode believes nothing it says of
 * itself: the version, every size and count against the limits (a side of
 * 8192, 16 megapixels a layer, 64 layers, 64 megapixels in all layers) in
 * arithmetic that cannot overflow, every offset and length against the
 * bytes really given, the check sum, every run against the pixels that are
 * left. A run-packed layer shorter than its pixels could possibly need is
 * refused before memory is asked for, so a file makes the reader allocate at
 * most about a hundred times its own size, and never more than the limits.
 * Nothing is read past `n`, nothing written past a layer. A refused file
 * leaves no document, and rimg_error_text says why. */
#ifndef RIO_IMAGE_RIMG_H
#define RIO_IMAGE_RIMG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "layers.h"

#define RIMG_VERSION 1u
#define RIMG_HEADER 32u
#define RIMG_ENTRY 64u
#define RIMG_RUN_MAX 129u /* pixels one run stands for at the most */
#define RIMG_FILE_MAX ((size_t)DOC_TOTAL_PIXELS_MAX * 4u + ((size_t)1u << 20)) /* a file longer than this is not read */

enum rimg_error {
    RIMG_OK,
    RIMG_TRUNCATED,   /* shorter than what it says it holds */
    RIMG_NOT_RIMG,    /* another kind of file */
    RIMG_VERSION_NEW, /* a version this program does not know */
    RIMG_TOO_LARGE,   /* a size or a count past the limits, or none */
    RIMG_DAMAGED,     /* a field, the check sum or a run that cannot be */
    RIMG_NO_MEMORY,
    RIMG_ERRORS
};

/* Whether the bytes begin as this kind of file does. */
bool rimg_is(const uint8_t *bytes, size_t n);

/* The document as a file's bytes, *n of them, from malloc (the caller
 * frees). Each layer is packed as runs where that is shorter than raw. NULL,
 * with *n 0, for a document with no layer or past the limits, or no memory. */
uint8_t *rimg_encode(const struct document *d, size_t *n);

/* The file's bytes as a document with pixels of its own (doc_end frees
 * them). RIMG_OK, or why not: `d` is then empty. */
enum rimg_error rimg_decode(const uint8_t *bytes, size_t n, struct document *d);

/* What to tell a person ("The file is cut short."). */
const char *rimg_error_text(enum rimg_error error);

#endif
