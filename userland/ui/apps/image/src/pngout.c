/* pngout — see pngout.h. */
#include "pngout.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "png.h"

#define SIGNATURE 8u
#define CHUNK 12u         /* a chunk's length, name and check sum around its data */
#define HEADER 13u        /* IHDR's data */
#define STORED_MAX 65535u /* a stored block's bytes at the most */
#define STORED_HEAD 5u    /* its last-block flag, its length and the length's complement */

static bool is_written(int32_t width, int32_t height) {
    return width > 0 && height > 0 && width <= PNG_SIDE_MAX && height <= PNG_SIDE_MAX &&
           (uint64_t)width * (uint64_t)height <= PNG_PIXELS_MAX;
}

/* The bytes of the rows as PNG has them: each row a filter byte, then four bytes a pixel. */
static size_t rows_size(int32_t width, int32_t height) {
    return (size_t)height * (1u + 4u * (size_t)width);
}

/* How long the zlib stream of `raw` bytes in stored blocks is: two bytes of header, the blocks, the Adler-32. */
static size_t stream_size(size_t raw) {
    return 2u + raw + STORED_HEAD * ((raw + STORED_MAX - 1u) / STORED_MAX) + 4u;
}

size_t pngout_size(int32_t width, int32_t height) {
    if (!is_written(width, height)) {
        return 0;
    }
    return SIGNATURE + CHUNK + HEADER + CHUNK + stream_size(rows_size(width, height)) + CHUNK;
}

static void put32(uint8_t *at, uint32_t value) {
    at[0] = (uint8_t)(value >> 24), at[1] = (uint8_t)(value >> 16), at[2] = (uint8_t)(value >> 8), at[3] = (uint8_t)value;
}

/* A chunk closed around `n` bytes of data that already lie 8 bytes after `at`; where the next chunk begins. */
static uint8_t *close_chunk(uint8_t *at, const char *name, size_t n) {
    put32(at, (uint32_t)n);
    memcpy(at + 4, name, 4);
    put32(at + 8u + n, png_crc32(0, at + 4, 4u + n));
    return at + CHUNK + n;
}

/* The rows as PNG has them, each with filter 0 (none) before it. */
static void put_rows(uint8_t *at, const uint32_t *px, int32_t width, int32_t height) {
    for (size_t i = 0; i < (size_t)width * (size_t)height; i++) {
        if (i % (size_t)width == 0) {
            *at++ = 0;
        }
        *at++ = (uint8_t)(px[i] >> 16), *at++ = (uint8_t)(px[i] >> 8), *at++ = (uint8_t)px[i], *at++ = (uint8_t)(px[i] >> 24);
    }
}

/* `raw` as a zlib stream of stored blocks, the last one marked. */
static void put_stream(uint8_t *at, const uint8_t *raw, size_t n) {
    *at++ = 0x78, *at++ = 0x01; /* deflate with a 32K window; the pair divisible by 31 */
    for (size_t done = 0; done < n;) {
        size_t block = n - done < STORED_MAX ? n - done : STORED_MAX;
        *at++ = done + block == n ? 1 : 0;
        *at++ = (uint8_t)block, *at++ = (uint8_t)(block >> 8);
        *at++ = (uint8_t)~block, *at++ = (uint8_t)(~block >> 8);
        memcpy(at, raw + done, block);
        at += block, done += block;
    }
    put32(at, png_adler32(1, raw, n));
}

/* The whole file put at `file`, `raw` holding the picture's rows. */
static void put_file(uint8_t *file, const uint8_t *raw, int32_t width, int32_t height) {
    static const uint8_t signature[SIGNATURE] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    static const uint8_t kind[5] = {8, 6, 0, 0, 0}; /* 8 bits a channel, colour type 6, no interlace */
    size_t rows = rows_size(width, height);
    uint8_t *at = file + SIGNATURE;
    memcpy(file, signature, SIGNATURE);
    put32(at + 8, (uint32_t)width), put32(at + 12, (uint32_t)height);
    memcpy(at + 16, kind, sizeof kind);
    at = close_chunk(at, "IHDR", HEADER);
    put_stream(at + 8, raw, rows);
    at = close_chunk(at, "IDAT", stream_size(rows));
    (void)close_chunk(at, "IEND", 0);
}

uint8_t *pngout_encode(const uint32_t *px, int32_t width, int32_t height, size_t *n) {
    size_t size = px != NULL ? pngout_size(width, height) : 0;
    uint8_t *file = size != 0 ? malloc(size) : NULL;
    uint8_t *raw = file != NULL ? malloc(rows_size(width, height)) : NULL;
    *n = 0;
    if (raw == NULL) {
        free(file);
        return NULL;
    }
    put_rows(raw, px, width, height);
    put_file(file, raw, width, height);
    free(raw);
    *n = size;
    return file;
}
