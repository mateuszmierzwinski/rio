/* barsample — reads what the screen shows of a film whose every frame carries
 * its number as sixteen black and white bars (bit 0 at the left), many times
 * a second, and prints the numbers: shown in order, they never go backwards.
 * Made to find frames shown out of order (Matt's phone film, 2026-12-29).
 *
 * The film:  ffmpeg -f lavfi -i color=c=gray:s=1920x1080:r=30:d=40 -vf
 *            "geq=lum='255*mod(floor(N/pow(2,floor(X*16/W))),2)':cb=128:cr=128" -c:v libx264 bars.mp4
 * The screen is read from /dev/fb0, which with flips is displayd's mirror:
 * start displayd with DISPLAYD_MIRROR_MS=20.
 *
 *   barsample <left> <right> <row> <screen width> <samples a second> <seconds>
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define BARS 16

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* The number the row shows between `left` and `right`; -1 when a bar is neither black nor white. */
static long number_in(const uint8_t *row, int left, int right) {
    long n = 0;
    for (int b = 0; b < BARS; b++) {
        int x = left + (2 * b + 1) * (right - left) / (2 * BARS);
        int level = row[4 * x + 1]; /* green */
        if (level > 70 && level < 185) {
            return -1;
        }
        n |= (long)(level >= 185) << b;
    }
    return n;
}

int main(int argc, char **argv) {
    static uint8_t row[4 * 4096];
    int left, right, y, width, hz, fd;
    long last = -1, back = 0, unread = 0, samples = 0;
    double from, length;
    if (argc != 7) {
        fprintf(stderr, "usage: barsample <left> <right> <row> <screen width> <samples a second> <seconds>\n");
        return 2;
    }
    left = atoi(argv[1]), right = atoi(argv[2]), y = atoi(argv[3]), width = atoi(argv[4]), hz = atoi(argv[5]);
    length = atof(argv[6]);
    fd = open("/dev/fb0", O_RDONLY);
    if (fd < 0 || width <= 0 || width > 4096 || left < 0 || right > width || left >= right || hz <= 0) {
        perror("barsample: /dev/fb0");
        return 1;
    }
    for (from = seconds_now(); seconds_now() - from < length; samples++) {
        long n = pread(fd, row, (size_t)width * 4u, (off_t)y * width * 4) == (ssize_t)width * 4 ? number_in(row, left, right) : -1;
        unread += n < 0;
        if (n >= 0 && n != last && getenv("BARSAMPLE_ALL") != NULL) {
            printf("%.3f %ld\n", seconds_now() - from, n);
        }
        if (n >= 0 && n < last) {
            back++;
            printf("%.3f back: %ld after %ld\n", seconds_now() - from, n, last);
        }
        last = n >= 0 ? n : last;
        usleep(1000000u / (unsigned)hz);
    }
    printf("barsample: %ld samples, %ld unread, last frame %ld, went backwards %ld times\n", samples, unread, last, back);
    return back == 0 ? 0 : 1;
}
