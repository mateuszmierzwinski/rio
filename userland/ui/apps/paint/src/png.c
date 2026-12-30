#define _GNU_SOURCE
#include "png.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define SIGNATURE 8u
#define CHUNK 12u       /* a chunk's length, name and check sum around its data */
#define HEADER 13u      /* IHDR's data */
#define STORED_MAX 65535u /* a stored block's bytes at the most */
#define STORED_HEAD 5u  /* its last-block flag, its length and the length's complement */
#define ADLER 65521u

uint32_t png_crc32(uint32_t crc, const uint8_t *bytes, size_t n) {
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

uint32_t png_adler32(uint32_t adler, const uint8_t *bytes, size_t n) {
    uint32_t low = adler & 0xffffu, high = adler >> 16;
    for (size_t i = 0; i < n; i++) {
        low = (low + bytes[i]) % ADLER;
        high = (high + low) % ADLER;
    }
    return high << 16 | low;
}

static bool is_written(int32_t width, int32_t height) {
    return width > 0 && height > 0 && width <= PNG_SIDE_MAX && height <= PNG_SIDE_MAX &&
           (uint64_t)width * (uint64_t)height <= PNG_PIXELS_MAX;
}

/* The bytes of the rows as PNG has them: each row a filter byte, then three bytes a pixel. */
static size_t rows_size(int32_t width, int32_t height) {
    return (size_t)height * (1u + 3u * (size_t)width);
}

/* How long the zlib stream of `raw` bytes in stored blocks is: two bytes of header, the blocks, the Adler-32. */
static size_t stream_size(size_t raw) {
    return 2u + raw + STORED_HEAD * ((raw + STORED_MAX - 1u) / STORED_MAX) + 4u;
}

size_t png_size(int32_t width, int32_t height) {
    if (!is_written(width, height)) {
        return 0;
    }
    return SIGNATURE + CHUNK + HEADER + CHUNK + stream_size(rows_size(width, height)) + CHUNK;
}

static void put32(uint8_t *at, uint32_t value) {
    at[0] = (uint8_t)(value >> 24), at[1] = (uint8_t)(value >> 16), at[2] = (uint8_t)(value >> 8), at[3] = (uint8_t)value;
}

/* A chunk closed around `n` bytes of data that already lie 8 bytes after
 * `at`: its length and name before them, its check sum after. Where the next
 * chunk begins. */
static uint8_t *close_chunk(uint8_t *at, const char *name, size_t n) {
    put32(at, (uint32_t)n);
    memcpy(at + 4, name, 4);
    put32(at + 8u + n, png_crc32(0, at + 4, 4u + n));
    return at + CHUNK + n;
}

/* IHDR's data: the size, 8 bits a channel, colour type 2 (red, green, blue), and no interlace. */
static void put_header(uint8_t *at, int32_t width, int32_t height) {
    static const uint8_t rest[5] = {8, 2, 0, 0, 0};
    put32(at, (uint32_t)width);
    put32(at + 4, (uint32_t)height);
    memcpy(at + 8, rest, sizeof rest);
}

/* The picture's rows as PNG has them, each with filter 0 (none) before it. */
static void put_rows(uint8_t *at, const struct canvas *picture) {
    for (int32_t y = 0; y < picture->height; y++) {
        const uint32_t *row = picture->px + (size_t)y * (size_t)picture->stride;
        *at++ = 0;
        for (int32_t x = 0; x < picture->width; x++) {
            *at++ = (uint8_t)(row[x] >> 16), *at++ = (uint8_t)(row[x] >> 8), *at++ = (uint8_t)row[x];
        }
    }
}

/* `raw` as a zlib stream of stored blocks, the last one marked, each with
 * its length and that length's complement, low byte first. */
static void put_stream(uint8_t *at, const uint8_t *raw, size_t n) {
    *at++ = 0x78, *at++ = 0x01; /* deflate with a 32K window; no preset dictionary, and the pair divisible by 31 */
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

/* The whole file put at `file`, `raw` being room for the picture's rows. */
static void put_file(uint8_t *file, uint8_t *raw, const struct canvas *picture) {
    static const uint8_t signature[SIGNATURE] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    size_t rows = rows_size(picture->width, picture->height);
    uint8_t *at = file + SIGNATURE;
    memcpy(file, signature, SIGNATURE);
    put_header(at + 8, picture->width, picture->height);
    at = close_chunk(at, "IHDR", HEADER);
    put_rows(raw, picture);
    put_stream(at + 8, raw, rows);
    at = close_chunk(at, "IDAT", stream_size(rows));
    (void)close_chunk(at, "IEND", 0);
}

uint8_t *png_encode(const struct canvas *picture, size_t *n) {
    size_t size = picture->px != NULL ? png_size(picture->width, picture->height) : 0;
    uint8_t *file = size != 0 ? malloc(size) : NULL;
    uint8_t *raw = file != NULL ? malloc(rows_size(picture->width, picture->height)) : NULL;
    *n = 0;
    if (raw == NULL) {
        free(file);
        return NULL;
    }
    put_file(file, raw, picture);
    free(raw);
    *n = size;
    return file;
}

/* `n` bytes written as a new file at `path`. 0, or -1 with errno. */
static int write_whole(const char *path, const uint8_t *bytes, size_t n) {
    FILE *f = fopen(path, "wb");
    bool written = f != NULL && fwrite(bytes, 1, n, f) == n;
    int failed = written ? 0 : errno;
    if (f != NULL && fclose(f) != 0 && written) {
        failed = errno;
    }
    errno = failed;
    return failed == 0 ? 0 : -1;
}

int png_save(const struct canvas *picture, const char *path) {
    char beside[1024];
    size_t n = 0;
    uint8_t *file = png_encode(picture, &n);
    int failed = 0;
    if (file == NULL) {
        errno = EINVAL; /* no picture of a size that is written, or no memory for it */
        return -1;
    }
    if (snprintf(beside, sizeof beside, "%s.part", path) >= (int)sizeof beside) {
        failed = ENAMETOOLONG;
    } else if (write_whole(beside, file, n) != 0 || rename(beside, path) != 0) {
        failed = errno;
        (void)unlink(beside);
    }
    free(file);
    errno = failed;
    return failed == 0 ? 0 : -1;
}

bool png_is_named(const char *path) {
    size_t n = strlen(path);
    return n >= 4u && strcasecmp(path + n - 4u, ".png") == 0;
}

bool png_name(char *path, size_t room) {
    size_t n = strlen(path);
    if (png_is_named(path)) {
        return true;
    }
    if (n + 5u > room) {
        return false;
    }
    memcpy(path + n, ".png", 5);
    return true;
}
