/* motion_bench: what one picture costs the kit on this machine, in
 * microseconds: a 640 by 480 uncompressed picture reduced to luma, and the
 * luma judged for moves. The pictures are made in code (stage.h): a room, a
 * player who leans, jumps and crouches. The board's own figure is the
 * game's (-figures).
 *
 *   bazel run //userland/ui/apps/games/motion:motion_bench */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "motion.h"
#include "motion_luma.h"
#include "stage.h"

#define PICTURES 600u
#define ROOM_PICTURES 60u
#define SCALE 4u /* 640 by 480 */

static const struct motion_luma_mode vga = {MOTION_LUMA_YUYV, MOTION_W * SCALE, MOTION_H * SCALE, 30};

static int64_t microseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* The stage's next picture as the camera would send it: every sample four across and four down. */
static void camera_picture(struct stage *stage, uint8_t *yuyv) {
    static uint8_t luma[MOTION_PIXELS];
    stage_picture(stage, luma);
    for (uint32_t y = 0; y < vga.height; y++) {
        for (uint32_t x = 0; x < vga.width; x++) {
            yuyv[(y * vga.width + x) * 2u] = luma[y / SCALE * MOTION_W + x / SCALE];
            yuyv[(y * vga.width + x) * 2u + 1u] = 128;
        }
    }
}

/* The player of picture `i`: in after the room was watched, then leaning, jumping and crouching in turn. */
static void move_the_player(struct stage *stage, uint32_t i) {
    if (i == ROOM_PICTURES) {
        stage_enter(stage);
    }
    if (i > ROOM_PICTURES) {
        stage->x = MOTION_W / 2 + (int32_t)(i / 20u % 5u) * 5 - 10 + (int32_t)(i / 8u % 2u);
        stage->top = 30 + (i / 45u % 3u == 1u ? -8 : 0) + (i / 45u % 3u == 2u ? 22 : 0);
    }
}

int main(void) {
    static struct motion kit;
    static struct stage stage;
    static uint8_t luma[MOTION_PIXELS];
    uint8_t *yuyv = malloc(motion_luma_bytes(&vga));
    int64_t reduce_us = 0, moves_us = 0, began;
    uint32_t refused = yuyv != NULL ? 0 : 1u;
    motion_begin(&kit);
    stage_begin(&stage, 9);
    for (uint32_t i = 0; yuyv != NULL && i < PICTURES; i++) {
        move_the_player(&stage, i);
        camera_picture(&stage, yuyv);
        began = microseconds();
        refused += motion_luma_reduce(yuyv, motion_luma_bytes(&vga), &vga, luma) ? 0u : 1u;
        reduce_us += microseconds() - began;
        began = microseconds();
        refused += motion_frame(&kit, luma, sizeof luma, (int64_t)i * 33) ? 0u : 1u;
        moves_us += microseconds() - began;
    }
    printf("motion_bench: %u pictures of 640 x 480: %lld us a picture reduced to luma, %lld us judged for moves; %u jumps read\n",
           PICTURES, (long long)(reduce_us / PICTURES), (long long)(moves_us / PICTURES), kit.moves.jumps);
    free(yuyv);
    return refused == 0 && kit.moves.ready && kit.moves.jumps > 0 ? 0 : 1;
}
