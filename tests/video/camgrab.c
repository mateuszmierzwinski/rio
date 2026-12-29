/* camgrab — pictures from a USB camera (/dev/video0, plan K10.3): what it
 * offers, then so many pictures at one size, and the last one saved.
 *
 *   camgrab                         lists the sizes the camera offers
 *   camgrab <width> <height> <pictures> <file> [fps] [yuy2]
 *
 * MJPEG unless "yuy2" is given: the file is then a JPEG any viewer opens.
 * It says how many pictures a second really came and how many the kernel
 * dropped for a lost packet. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define VIDEO_LIST 0xc2847601u
#define VIDEO_SETUP 0xc0147602u
#define VIDEO_START 0x00007603u
#define VIDEO_STOP 0x00007604u
#define VIDEO_STATUS 0x80207605u
#define VIDEO_MJPEG 1u
#define VIDEO_YUY2 2u
#define VIDEO_MODES 40u

struct video_mode {
    uint32_t format, width, height, fps;
};

struct video_list {
    uint32_t count;
    struct video_mode mode[VIDEO_MODES];
};

struct video_setup {
    uint32_t format, width, height, fps, max_bytes;
};

struct video_status {
    uint64_t pictures, dropped, packets;
    uint32_t running, packet_bytes;
};

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec / 1e9;
}

static int list_the_sizes(int fd) {
    static struct video_list l;
    if (ioctl(fd, VIDEO_LIST, &l) != 0) {
        perror("camgrab: list");
        return 1;
    }
    for (uint32_t i = 0; i < l.count; i++) {
        printf("%s %ux%u up to %u a second\n", l.mode[i].format == VIDEO_MJPEG ? "mjpeg" : "yuy2 ", l.mode[i].width,
               l.mode[i].height, l.mode[i].fps);
    }
    return 0;
}

/* Reads `wanted` pictures into `room`; the last one's length, or -1 said. */
static long read_the_pictures(int fd, uint8_t *room, uint32_t bytes, long wanted, long *smallest, long *largest) {
    long last = 0;
    for (long i = 0; i < wanted; i++) {
        last = read(fd, room, bytes);
        if (last <= 0) {
            perror("camgrab: read");
            return -1;
        }
        *smallest = i == 0 || last < *smallest ? last : *smallest;
        *largest = last > *largest ? last : *largest;
    }
    return last;
}

static int grab(int fd, struct video_setup *s, long wanted, const char *path) {
    struct video_status st = {0};
    long smallest = 0, largest = 0, last;
    uint8_t *room;
    double from, took;
    FILE *out;
    if (ioctl(fd, VIDEO_SETUP, s) != 0 || ioctl(fd, VIDEO_START, 0) != 0) {
        perror("camgrab: setup or start");
        return 1;
    }
    room = malloc(s->max_bytes);
    from = seconds_now();
    last = room != NULL ? read_the_pictures(fd, room, s->max_bytes, wanted, &smallest, &largest) : -1;
    took = seconds_now() - from;
    (void)ioctl(fd, VIDEO_STATUS, &st);
    (void)ioctl(fd, VIDEO_STOP, 0);
    if (last < 0) {
        return 1;
    }
    out = fopen(path, "wb");
    if (out != NULL) {
        fwrite(room, 1, (size_t)last, out);
        fclose(out);
    }
    printf("camgrab: %ld pictures of %ux%u in %.2f s: %.1f a second, %ld to %ld bytes each; the kernel dropped %llu, %u-byte packets\n",
           wanted, s->width, s->height, took, (double)wanted / took, smallest, largest, (unsigned long long)st.dropped,
           st.packet_bytes);
    printf("camgrab: the last one starts %02x %02x and is in %s\n", room[0], room[1], path);
    return 0;
}

int main(int argc, char **argv) {
    struct video_setup s = {.format = VIDEO_MJPEG, .fps = 30};
    int fd = open("/dev/video0", O_RDWR);
    if (fd < 0) {
        perror("camgrab: /dev/video0");
        return 1;
    }
    if (argc < 5) {
        return list_the_sizes(fd);
    }
    s.width = (uint32_t)atoi(argv[1]);
    s.height = (uint32_t)atoi(argv[2]);
    s.fps = argc >= 6 ? (uint32_t)atoi(argv[5]) : 30u;
    s.format = argc >= 7 && strcmp(argv[6], "yuy2") == 0 ? VIDEO_YUY2 : VIDEO_MJPEG;
    return grab(fd, &s, atol(argv[3]), argv[4]);
}
