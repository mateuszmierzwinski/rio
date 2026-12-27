/* acceldemo — a desktop's worth of drawing through the accelerant, to learn
 * what a frame costs before the display server is moved onto it (plan
 * E2.15): a wallpaper gradient, windows with soft shadows, round corners,
 * a picture for a body and a tab, a translucent panel, rows of small
 * glyph-sized quads, all moving, every frame listed anew.
 *
 *   acceldemo [-offscreen] [-size w h] [-windows n] [-seconds n] [-ppm file]
 *
 * On the display a frame is a vsync, so the rate says whether one was
 * missed; -offscreen draws as fast as the GPU goes: what a frame costs. */
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "accel_vk.h"
#include "drawlist.h"

#define BODY_W 256u
#define BODY_H 160u

static struct accel_quad quads[ACCEL_QUADS_MAX];
static struct accel_batch batches[ACCEL_BATCHES_MAX];

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* A window's body: lines of "text" on paper, as B, G, R, A. */
static uint32_t body_texture(struct accel *a, uint32_t tint) {
    static uint8_t px[BODY_W * BODY_H * 4u];
    for (uint32_t y = 0; y < BODY_H; y++) {
        for (uint32_t x = 0; x < BODY_W; x++) {
            int ink = y % 12u > 7u && x > 12u && x < BODY_W - 20u - (y * 37u) % 90u && (x / 3u + y / 12u) % 7u != 0u;
            uint8_t *p = &px[(y * BODY_W + x) * 4u];
            p[0] = ink ? 40 : (uint8_t)(244u - (tint & 15u)), p[1] = ink ? 40 : 246, p[2] = ink ? 44 : 248, p[3] = 255;
        }
    }
    return accel_texture(a, BODY_W, BODY_H, px);
}

/* One window: its shadow, its tab, its body, a row of glyph-sized marks in the tab. */
static void window(struct accel_list *l, struct accel_rect at, uint32_t body, uint32_t accent) {
    struct accel_rect tab = {at.x, at.y - 26.0f, 180.0f, 34.0f};
    accel_shadow(l, (struct accel_rect){at.x, at.y + 6.0f, at.w, at.h}, 10.0f, 28.0f, 0x66000000u);
    accel_round(l, tab, 8.0f, accent);
    for (uint32_t g = 0; g < 14u; g++) {
        accel_fill(l, (struct accel_rect){tab.x + 14.0f + 9.0f * (float)g, tab.y + 9.0f, 6.0f, 10.0f}, 0xe0ffffffu);
    }
    accel_picture_opaque(l, at, body, (struct accel_rect){0, 0, 1, 1}, 10.0f);
}

/* The whole desktop at time t. */
static void scene(struct accel_list *l, uint32_t w, uint32_t h, uint32_t windows, const uint32_t *bodies, double t) {
    static const uint32_t accents[4] = {0xffe9b44cu, 0xff4c8fe9u, 0xff5cc26au, 0xffd9534fu};
    accel_list_reset(l);
    if (windows >= 96u && windows <= 98u) { /* -windows 96: nothing at all, what a cleared picture costs; 98: a line a tile row (every tile, a sixteenth of the pixels); 97: one block of a sixteenth of the tiles */
        for (uint32_t y = 8u; windows == 98u && y < h; y += 16u) {
            accel_fill(l, (struct accel_rect){0, (float)y, (float)w, 1.0f}, 0xff24406eu);
        }
        if (windows == 97u) {
            accel_fill(l, (struct accel_rect){0, 0, (float)(w / 4u), (float)(h / 4u)}, 0xff24406eu);
        }
        return;
    }
    accel_gradient(l, (struct accel_rect){0, 0, (float)w, (float)h}, 0xff24406eu, 0xff0c1424u);
    if (windows >= 99u) { /* -windows 99: the wallpaper alone, what a screen of plain pixels costs; 100 + n: n more over it */
        for (uint32_t i = 99u; i < windows; i++) {
            accel_gradient(l, (struct accel_rect){0, 0, (float)w, (float)h}, 0xff000000u | ((0x24406eu + i * 0x030303u) & 0xffffffu), 0xff0c1424u);
        }
        return;
    }
    for (uint32_t i = 0; i < windows; i++) {
        float phase = (float)t * 0.6f + (float)i * 1.7f;
        struct accel_rect at = {(float)w * 0.08f + (float)i * (float)w * 0.6f / (float)(windows + 1u) +
                                    60.0f * sinf(phase),
                                (float)h * 0.16f + (float)i * 34.0f + 40.0f * cosf(phase * 0.8f), (float)w * 0.42f,
                                (float)h * 0.5f};
        window(l, at, bodies[i % 4u], accents[i % 4u]);
    }
    accel_round(l, (struct accel_rect){(float)w - 300.0f, 12.0f, 288.0f, (float)h - 24.0f}, 14.0f, 0x99f4f6f8u);
    for (uint32_t row = 0; row < 12u; row++) { /* the panel's lines */
        accel_fill(l, (struct accel_rect){(float)w - 280.0f, 40.0f + 26.0f * (float)row, 180.0f + (float)(row * 13u % 60u),
                                          8.0f},
                   0xc0202428u);
    }
}

struct options {
    bool offscreen;
    uint32_t windows;
    double seconds;
    const char *ppm; /* -ppm: the last frame into this file (offscreen) */
    uint32_t width, height; /* -size w h: offscreen's */
};

static struct options options(int argc, char **argv) {
    struct options o = {false, 4u, 10.0, NULL, 1280u, 720u};
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-offscreen") == 0) {
            o.offscreen = true;
        } else if (strcmp(argv[i], "-windows") == 0 && i + 1 < argc) {
            o.windows = (uint32_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "-seconds") == 0 && i + 1 < argc) {
            o.seconds = atof(argv[++i]);
        } else if (strcmp(argv[i], "-size") == 0 && i + 2 < argc) {
            o.width = (uint32_t)atoi(argv[++i]), o.height = (uint32_t)atoi(argv[++i]);
        } else if (strcmp(argv[i], "-ppm") == 0 && i + 1 < argc) {
            o.ppm = argv[++i];
        }
    }
    return o;
}

/* Frames for the seconds asked; the sums of where their time went. */
static int run(struct accel *a, const struct options *o, const uint32_t *bodies) {
    struct accel_list list;
    struct accel_times sum = {0, 0, 0}, t;
    uint32_t w, h, frames = 0;
    double from = now_s(), build = 0, t0;
    int rc = 0;
    accel_size(a, &w, &h);
    accel_list_init(&list, quads, ACCEL_QUADS_MAX, batches, ACCEL_BATCHES_MAX, (int32_t)w, (int32_t)h);
    while (rc == 0 && now_s() - from < o->seconds) {
        t0 = now_s();
        scene(&list, w, h, o->windows, bodies, now_s() - from);
        build += now_s() - t0;
        rc = accel_frame(a, &list, 0xff000000u, &t);
        sum.waited += t.waited, sum.listed += t.listed, sum.handed += t.handed;
        frames++;
    }
    rc = rc != 0 ? rc : accel_finish(a);
    printf("acceldemo: %ux%u %s, %u windows, %u quads in %u draws a frame\n", w, h,
           o->offscreen ? "offscreen" : "on the display", o->windows, list.n, list.nb);
    printf("acceldemo: %u frames in %.2f s: %.1f a second (rc %d)\n", frames, now_s() - from,
           (double)frames / (now_s() - from), rc);
    printf("acceldemo: a frame's CPU: %.3f ms the list, %.3f ms copying and recording, %.3f ms handing over; "
           "%.3f ms waiting for its picture\n",
           build * 1e3 / frames, sum.listed / frames, sum.handed / frames, sum.waited / frames);
    return rc;
}

int main(int argc, char **argv) {
    struct options o = options(argc, argv);
    struct accel *a = accel_open(o.offscreen, o.width, o.height);
    uint32_t bodies[4];
    int rc;
    if (a == NULL) {
        return 77; /* no GPU here: skipped, as the ladder says it */
    }
    for (uint32_t i = 0; i < 4u; i++) {
        bodies[i] = body_texture(a, i * 5u);
    }
    rc = run(a, &o, bodies);
    if (rc == 0 && o.ppm != NULL && accel_snapshot(a, o.ppm) != 0) {
        fprintf(stderr, "acceldemo: no snapshot in %s\n", o.ppm);
    }
    accel_close(a);
    return rc != 0;
}
