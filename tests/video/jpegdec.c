/* jpegdec — a JPEG file decoded by the chip's JPEG unit through
 * /dev/jpeg-decoder (plan K10.12), timed: the file is written to the device,
 * what came of it is asked, and the picture (its luma, then Cb and Cr side by
 * side) is read. With -o the picture is kept as raw bytes for a comparison
 * elsewhere.
 *
 *   jpegdec <file.jpg> [times, 1 without] [-o raw file]
 *   JPEG_SCALE=1 jpegdec ...            the unit scales the picture by 2 each way (2: by 4, 3: by 8)
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define JPEG_DECODER_INFO 0x80204a01u
#define JPEG_DECODER_SCALE 0x40044a02u
#define DEVICE "/dev/jpeg-decoder"

struct jpeg_decoder_info {
    uint32_t width, height, rows, luma_stride, chroma_stride, luma_bytes, chroma_bytes, sampling;
};

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* The file whole; NULL when it cannot be read. */
static uint8_t *whole_file(const char *path, long *n) {
    FILE *f = fopen(path, "rb");
    uint8_t *bytes;
    *n = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    bytes = *n > 0 && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)*n) : NULL;
    if (bytes != NULL && fread(bytes, 1, (size_t)*n, f) != (size_t)*n) {
        free(bytes);
        bytes = NULL;
    }
    if (f != NULL) {
        fclose(f);
    }
    return bytes;
}

/* One decode: written, asked about, read. The seconds each part took; false when any failed. */
static int decode_once(int fd, const uint8_t *jpeg, long n, struct jpeg_decoder_info *info, uint8_t **picture, double took[2]) {
    double t0 = seconds_now(), t1;
    long all;
    if (write(fd, jpeg, (size_t)n) != n || ioctl(fd, JPEG_DECODER_INFO, info) != 0) {
        return -1;
    }
    t1 = seconds_now();
    all = (long)info->luma_bytes + info->chroma_bytes;
    *picture = realloc(*picture, (size_t)all);
    for (long got = 0, r = 1; *picture != NULL && got < all; got += r) {
        r = read(fd, *picture + got, (size_t)(all - got));
        if (r <= 0) {
            return -1;
        }
    }
    if (*picture == NULL) {
        return -1;
    }
    took[0] = t1 - t0, took[1] = seconds_now() - t1;
    return 0;
}

static void keep(const char *path, const uint8_t *picture, const struct jpeg_decoder_info *info) {
    FILE *f = fopen(path, "wb");
    if (f != NULL) {
        fwrite(picture, 1, (size_t)info->luma_bytes + info->chroma_bytes, f);
        fclose(f);
    }
}

int main(int argc, char **argv) {
    struct jpeg_decoder_info info = {0};
    const char *out = argc >= 5 && strcmp(argv[3], "-o") == 0 ? argv[4] : argc >= 4 && strcmp(argv[2], "-o") == 0 ? argv[3] : NULL;
    int times = argc >= 3 && strcmp(argv[2], "-o") != 0 ? atoi(argv[2]) : 1, fd = open(DEVICE, O_RDWR);
    double took[2], decode = 0, copy = 0;
    uint8_t *picture = NULL;
    long n = 0;
    uint8_t *jpeg = argc >= 2 ? whole_file(argv[1], &n) : NULL;
    if (jpeg == NULL || fd < 0 || times < 1) {
        fprintf(stderr, "usage: jpegdec <file.jpg> [times] [-o raw file]: %s\n", strerror(errno));
        return 2;
    }
    if (getenv("JPEG_SCALE") != NULL) { /* 1 to 3: the unit scales by 2, 4 or 8 each way */
        uint32_t by = (uint32_t)atoi(getenv("JPEG_SCALE"));
        if (ioctl(fd, JPEG_DECODER_SCALE, &by) != 0) {
            fprintf(stderr, "jpegdec: scale %u: %s\n", by, strerror(errno));
            return 1;
        }
    }
    for (int i = 0; i < times; i++) {
        if (decode_once(fd, jpeg, n, &info, &picture, took) != 0) {
            fprintf(stderr, "jpegdec: %s: %s\n", argv[1], strerror(errno));
            return 1;
        }
        decode += i == 0 && times > 1 ? 0 : took[0], copy += i == 0 && times > 1 ? 0 : took[1]; /* the first of several is the warm-up */
    }
    times -= times > 1 ? 1 : 0;
    printf("jpegdec: %ux%u (%u rows written, sampling %u, rows of %u): decoded in %.2f ms, the picture read in %.2f ms, %d time(s)\n",
           info.width, info.height, info.rows, info.sampling, info.luma_stride, decode * 1e3 / times, copy * 1e3 / times, times);
    if (out != NULL) {
        keep(out, picture, &info);
    }
    return 0;
}
