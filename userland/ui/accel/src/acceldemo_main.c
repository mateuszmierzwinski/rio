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
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>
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
    bool check; /* -check: the renderer proved by pixels read back, no benchmark */
    const char *onto; /* -onto <named area>: drawing into the kernel's memory proved by reading it there */
};

static struct options options(int argc, char **argv) {
    struct options o = {false, 4u, 10.0, NULL, 1280u, 720u, false, NULL};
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
        } else if (strcmp(argv[i], "-check") == 0) {
            o.check = true, o.offscreen = true;
        } else if (strcmp(argv[i], "-onto") == 0 && i + 1 < argc) {
            o.onto = argv[++i];
        }
    }
    return o;
}

/* -check: what a display server needs of the renderer, proved by pixels read
 * back. A premultiplied layer over a plain ground, a part of it uploaded
 * again, the frame read into memory, a picture's number given back and
 * handed out again. */
#define CHECK_SIDE 64u

static bool near(const uint8_t *px, uint8_t b, uint8_t g, uint8_t r) {
    return abs(px[0] - b) <= 2 && abs(px[1] - g) <= 2 && abs(px[2] - r) <= 2;
}

/* One frame of a blue ground under the layer, and two of its pixels: inside the part that changes, and outside. */
static int ground_and_layer(struct accel *a, uint32_t layer, uint8_t *frame, uint32_t w, uint32_t h) {
    struct accel_list list;
    accel_list_init(&list, quads, ACCEL_QUADS_MAX, batches, ACCEL_BATCHES_MAX, (int32_t)w, (int32_t)h);
    accel_fill(&list, (struct accel_rect){0, 0, (float)w, (float)h}, 0xff0000ffu);
    accel_layer(&list, (struct accel_rect){0, 0, CHECK_SIDE, CHECK_SIDE}, layer, (struct accel_rect){0, 0, 1, 1}, 255);
    return accel_frame(a, &list, 0xff000000u, &(struct accel_times){0}) != 0 || accel_read(a, frame, w * 4u) != 0;
}

static int check(struct accel *a) {
    static uint8_t veil[CHECK_SIDE * CHECK_SIDE * 4u], green[CHECK_SIDE * CHECK_SIDE * 4u];
    uint32_t w, h, layer, again;
    uint8_t *frame;
    int bad;
    accel_size(a, &w, &h);
    frame = malloc((size_t)w * h * 4u);
    for (uint32_t i = 0; i < CHECK_SIDE * CHECK_SIDE; i++) { /* half-clear grey, and opaque green, both premultiplied */
        veil[4u * i] = veil[4u * i + 1u] = veil[4u * i + 2u] = 64, veil[4u * i + 3u] = 128;
        green[4u * i] = green[4u * i + 2u] = 0, green[4u * i + 1u] = green[4u * i + 3u] = 255;
    }
    layer = accel_texture(a, CHECK_SIDE, CHECK_SIDE, veil);
    bad = frame == NULL || layer == 0u || ground_and_layer(a, layer, frame, w, h);
    bad = bad || !near(frame + (10u * w + 10u) * 4u, 191, 64, 64) || !near(frame + (10u * w + 200u) * 4u, 255, 0, 0);
    bad = bad || accel_texture_update(a, layer, 0, 0, 32, 32, green, CHECK_SIDE * 4u) != 0;
    bad = bad || ground_and_layer(a, layer, frame, w, h);
    bad = bad || !near(frame + (10u * w + 10u) * 4u, 0, 255, 0) || !near(frame + (40u * w + 40u) * 4u, 191, 64, 64);
    accel_texture_free(a, layer);
    again = accel_texture(a, 8, 8, green);
    bad = bad || again != layer;
    printf("acceldemo: check: %s\n", bad ? "FAILED" : "a layer blended, a part uploaded again, the frame read back, a number reused");
    free(frame);
    return bad;
}

/* -onto: the renderer drawing into a named area of the kernel's (minikern:
 * `echo "area NAME size=16M rw=/path/of/acceldemo" > /dev/area-policy`), as
 * a display server's back buffer would be. The area is filled by this
 * program, given to the GPU, drawn into in one rectangle, made fresh and
 * read where it lies: the rectangle must be the GPU's, the rest what was
 * there. No copy is made of anything. */
struct area_range {
    uint64_t offset, bytes;
};
#define AREA_GPU_PART 0x40104101u
#define AREA_FRESH 0x40104102u
#define ONTO_W 640u
#define ONTO_H 480u
#define ONTO_WAS 0xff102030u

static int draw_onto(int dmabuf, double *ms) {
    struct accel *a = accel_open_onto(dmabuf, ONTO_W, ONTO_H, ONTO_W * 4u);
    struct accel_list list;
    double from;
    int rc = a == NULL;
    accel_list_init(&list, quads, ACCEL_QUADS_MAX, batches, ACCEL_BATCHES_MAX, (int32_t)ONTO_W, (int32_t)ONTO_H);
    accel_clip(&list, 64, 64, 128, 128);
    accel_fill(&list, (struct accel_rect){0, 0, ONTO_W, ONTO_H}, 0xff00ff00u);
    from = now_s();
    for (uint32_t i = 0; rc == 0 && i < 20u; i++) {
        rc = accel_frame_in(a, &list, 64, 64, 128, 128, (i & 1u) != 0, NULL) != 0 || accel_finish(a) != 0;
    }
    *ms = (now_s() - from) * 1e3 / 20.0;
    accel_close(a);
    return rc;
}

/* The second half of -onto: a picture that is the area's memory too, 128 x 64
 * pixels starting in the middle of a page. It is filled by this program,
 * drawn by the GPU into the back buffer, changed by this program and drawn
 * again: each time the back buffer must hold what the memory held, and
 * nothing was uploaded. */
#define SHARED_AT (8u * 1024u * 1024u + 3u * 4096u + 256u)
#define SHARED_W 128u
#define SHARED_H 64u

static void fill_shared(int area, uint32_t *shared, uint32_t color) {
    struct area_range pages = {SHARED_AT & ~4095u, 12u * 4096u};
    for (uint32_t i = 0; i < SHARED_W * SHARED_H; i++) {
        shared[i] = color ^ (i % SHARED_W) ^ (i / SHARED_W) << 8; /* each place its own: a picture taken from the wrong byte shows */
    }
    (void)ioctl(area, AREA_FRESH, &pages); /* out of the caches: the GPU reads memory */
}

static int shared_picture(int area, int back_dmabuf, uint32_t *back) {
    struct area_range pages = {SHARED_AT & ~4095u, 12u * 4096u}, all = {0, (uint64_t)ONTO_W * ONTO_H * 4u};
    uint32_t *shared = (uint32_t *)((uint8_t *)back + SHARED_AT);
    struct accel_rect at = {0, 0, SHARED_W, SHARED_H};
    struct accel_list list;
    struct accel *a;
    uint32_t picture, first, second;
    int dmabuf, bad;
    fill_shared(area, shared, 0xff3366ccu);
    dmabuf = ioctl(area, AREA_GPU_PART, &pages);
    a = dmabuf >= 0 ? accel_open_onto(back_dmabuf, ONTO_W, ONTO_H, ONTO_W * 4u) : NULL;
    picture = a != NULL ? accel_texture_onto(a, dmabuf, SHARED_W, SHARED_H, SHARED_AT & 4095u, SHARED_W * 4u) : 0u;
    accel_list_init(&list, quads, ACCEL_QUADS_MAX, batches, ACCEL_BATCHES_MAX, (int32_t)ONTO_W, (int32_t)ONTO_H);
    accel_clip(&list, 0, 0, (int32_t)SHARED_W, (int32_t)SHARED_H);
    accel_picture_opaque(&list, at, picture, (struct accel_rect){0, 0, 1, 1}, 0);
    bad = picture == 0u || accel_frame_in(a, &list, 0, 0, SHARED_W, SHARED_H, true, NULL) != 0 || accel_finish(a) != 0;
    (void)ioctl(area, AREA_FRESH, &all);
    first = back[10u * ONTO_W + 10u] ^ 10u ^ 10u << 8;
    bad = bad || back[0] != 0xff3366ccu || back[63u * ONTO_W + 127u] != (0xff3366ccu ^ 127u ^ 63u << 8);
    fill_shared(area, shared, 0xffcc6633u);
    bad = bad || accel_frame_in(a, &list, 0, 0, SHARED_W, SHARED_H, true, NULL) != 0 || accel_finish(a) != 0;
    (void)ioctl(area, AREA_FRESH, &all);
    second = back[10u * ONTO_W + 10u] ^ 10u ^ 10u << 8;
    bad = bad || first != 0xff3366ccu || second != 0xffcc6633u || back[70u * ONTO_W + 10u] == second;
    printf("acceldemo: a picture that is the area's memory: %s (first %08x, after the program changed it %08x)\n",
           bad ? "FAILED" : "drawn as it was, and as it became, with nothing uploaded", first, second);
    return bad;
}

static int onto(const char *name) {
    struct area_range all = {0, (uint64_t)ONTO_W * ONTO_H * 4u};
    char path[160];
    uint32_t *px;
    double ms = 0;
    int area, dmabuf, bad;
    snprintf(path, sizeof path, "/dev/area/%s", name);
    area = open(path, O_RDWR | O_CLOEXEC);
    px = area >= 0 ? mmap(NULL, 16u * 1024u * 1024u, PROT_READ | PROT_WRITE, MAP_SHARED, area, 0) : MAP_FAILED;
    if (px == MAP_FAILED) {
        fprintf(stderr, "acceldemo: %s cannot be opened and mapped\n", path);
        return 77;
    }
    for (uint32_t i = 0; i < ONTO_W * ONTO_H; i++) {
        px[i] = ONTO_WAS;
    }
    dmabuf = ioctl(area, AREA_GPU_PART, &all);
    bad = dmabuf < 0 || draw_onto(dmabuf, &ms) != 0 || ioctl(area, AREA_FRESH, &all) != 0;
    bad = bad || px[100u * ONTO_W + 100u] != 0xff00ff00u || px[64u * ONTO_W + 64u] != 0xff00ff00u;
    bad = bad || px[10u * ONTO_W + 10u] != ONTO_WAS || px[300u * ONTO_W + 300u] != ONTO_WAS ||
          px[63u * ONTO_W + 100u] != ONTO_WAS || px[192u * ONTO_W + 100u] != ONTO_WAS;
    printf("acceldemo: onto %s: %s (inside %08x, beside %08x, far %08x; %.2f ms a frame)\n", name,
           bad ? "FAILED" : "the rectangle is the GPU's and the rest is as it was", px[100u * ONTO_W + 100u],
           px[63u * ONTO_W + 100u], px[300u * ONTO_W + 300u], ms);
    return bad || shared_picture(area, dmabuf, px);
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
    struct accel *a = o.onto != NULL ? NULL : accel_open(o.offscreen, o.width, o.height);
    uint32_t bodies[4];
    int rc;
    if (o.onto != NULL) {
        return onto(o.onto);
    }
    if (a == NULL) {
        return 77; /* no GPU here: skipped, as the ladder says it */
    }
    for (uint32_t i = 0; i < 4u; i++) {
        bodies[i] = body_texture(a, i * 5u);
    }
    rc = o.check ? check(a) : run(a, &o, bodies);
    if (rc == 0 && o.ppm != NULL && accel_snapshot(a, o.ppm) != 0) {
        fprintf(stderr, "acceldemo: no snapshot in %s\n", o.ppm);
    }
    accel_close(a);
    return rc != 0;
}
