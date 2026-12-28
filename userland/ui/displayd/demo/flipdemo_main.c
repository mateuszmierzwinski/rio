/* flipdemo — the display's two buffers drawn by the accelerant and shown by flips (plan E2.15).
 *
 *   flipdemo [frames]
 *
 * A bar crosses the screen, a frame a vsync, each frame drawn whole into the buffer that is not
 * shown and then flipped to. It says how many flips were asked for and taken and how long they
 * took; /proc/display has the kernel's own count (flips_taken, flips_late). While it runs it holds
 * the display card, so the desktop is not seen; the console's picture comes back when it ends. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "accel_vk.h"
#include "drawlist.h"
#include "flip.h"

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static int32_t mode_side(const char *which, int32_t otherwise) {
    char line[96];
    int w = 0, h = 0;
    FILE *f = fopen("/proc/display", "r");
    while (f != NULL && fgets(line, sizeof line, f) != NULL) {
        (void)sscanf(line, "mode: %dx%d", &w, &h);
    }
    if (f != NULL) {
        fclose(f);
    }
    return w > 0 && h > 0 ? (which[0] == 'w' ? w : h) : otherwise;
}

int main(int argc, char **argv) {
    static struct accel_quad quads[64];
    static struct accel_batch batches[8];
    int32_t frames = argc > 1 ? atoi(argv[1]) : 300, w = mode_side("w", 1280), h = mode_side("h", 720);
    struct accel_list list;
    struct flip f;
    struct accel *a;
    double began;
    if (!flip_open(&f, w, h)) {
        return 1;
    }
    a = accel_open_onto_two(f.buffer[0].dmabuf, f.buffer[1].dmabuf, (uint32_t)w, (uint32_t)h, f.pitch);
    if (a == NULL) {
        fprintf(stderr, "flipdemo: the accelerant does not take the card's buffers\n");
        flip_close(&f);
        return 1;
    }
    began = now();
    for (int32_t n = 0; n < frames; n++) {
        float x = (float)((n * 8) % (w - 160));
        accel_list_init(&list, quads, 64, batches, 8, (uint32_t)w, (uint32_t)h);
        accel_fill(&list, (struct accel_rect){0, 0, (float)w, (float)h}, 0xff203040u);
        accel_round(&list, (struct accel_rect){x, (float)h / 2 - 60, 160, 120}, 18.0f, 0xfff0a030u);
        if (accel_frame_in(a, &list, 0, 0, w, h, true, NULL) != 0 || accel_finish(a) != 0) {
            fprintf(stderr, "flipdemo: frame %d was not drawn\n", n);
            break;
        }
        if (!flip_show(&f, accel_drawn_into(a)) || !flip_wait(&f, 100)) {
            fprintf(stderr, "flipdemo: frame %d was not shown\n", n);
        }
    }
    printf("flipdemo: %llu flips asked for, %llu taken, %llu timed out, in %.2f s (%.1f a second)\n",
           (unsigned long long)f.asked, (unsigned long long)f.taken, (unsigned long long)f.timed_out, now() - began,
           (double)f.taken / (now() - began));
    accel_close(a);
    flip_close(&f);
    return f.timed_out == 0 ? 0 : 1;
}
