#include "gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "accel_vk.h"
#include "rects.h"

static struct accel_quad quads[ACCEL_QUADS_MAX];
static struct accel_batch batches[ACCEL_BATCHES_MAX];

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

void gpu_report(const struct gpu *g) {
    double frames = (double)(g->frames != 0u ? g->frames : 1u);
    printf("displayd: the GPU's frames: %llu; a frame: %.2f ms keeping pictures in step (%.1f parts, %.0f pixels, "
           "%.2f pictures made), %.2f ms drawing, %.2f ms reading back\n",
           (unsigned long long)g->frames, g->spent_pictures * 1e3 / frames, (double)g->uploads / frames,
           (double)g->uploaded_pixels / frames, (double)g->made / frames, g->spent_drawing * 1e3 / frames,
           g->spent_reading * 1e3 / frames);
}

bool gpu_open(struct gpu *g, const struct scene *s) {
    memset(g, 0, sizeof *g);
    g->renderer = accel_open(true, (uint32_t)s->back.width, (uint32_t)s->back.height);
    return g->renderer != NULL;
}

void gpu_close(struct gpu *g) {
    accel_close(g->renderer);
    memset(g, 0, sizeof *g);
}

static void drop(struct gpu *g, struct gpu_picture *p) {
    if (p->number != 0u) {
        accel_texture_free(g->renderer, p->number);
    }
    *p = (struct gpu_picture){0};
}

/* A picture of the canvas's size and pixels (rows packed, whatever its stride). */
static void make(struct gpu *g, struct gpu_picture *p, const struct canvas *c) {
    uint32_t *packed = c->stride == c->width ? c->px : malloc((size_t)c->width * (size_t)c->height * sizeof *packed);
    for (int32_t y = 0; packed != NULL && packed != c->px && y < c->height; y++) {
        memcpy(packed + (size_t)y * (size_t)c->width, c->px + (size_t)y * (size_t)c->stride,
               (size_t)c->width * sizeof *packed);
    }
    p->number = packed != NULL ? accel_texture(g->renderer, (uint32_t)c->width, (uint32_t)c->height,
                                               (const uint8_t *)packed) : 0u;
    p->width = c->width, p->height = c->height;
    if (packed != c->px) {
        free(packed);
    }
    g->made++, g->uploaded_pixels += (uint64_t)c->width * (uint64_t)c->height;
}

/* A part of the canvas (in its own pixels) uploaded again. */
static void upload(struct gpu *g, const struct gpu_picture *p, const struct canvas *c, struct canvas_rect part) {
    part = rect_intersect(part, (struct canvas_rect){0, 0, c->width, c->height});
    if (!rect_empty(part)) {
        (void)accel_texture_update(g->renderer, p->number, (uint32_t)part.x, (uint32_t)part.y, (uint32_t)part.w,
                                   (uint32_t)part.h, (const uint8_t *)c->px, (uint32_t)c->stride * 4u);
        g->uploads++, g->uploaded_pixels += (uint64_t)part.w * (uint64_t)part.h;
    }
}

/* Whether the layer has a picture of its size already; when not, one is
 * made of all of it (or it is dropped with its canvas) and nothing is left
 * to upload. */
static bool has_picture(struct gpu *g, struct gpu_picture *p, const struct canvas *c) {
    if (c == NULL || c->px == NULL || c->width <= 0 || c->height <= 0) {
        drop(g, p);
        return false;
    }
    if (p->number != 0u && p->width == c->width && p->height == c->height) {
        return true;
    }
    drop(g, p);
    make(g, p, c);
    return false;
}

/* A layer the scene stamps (a shadow, a glass): whole again when its stamp moved. */
static void keep_stamped(struct gpu *g, struct gpu_picture *p, const struct canvas *c, uint32_t stamp) {
    if (has_picture(g, p, c) && p->stamp != stamp) {
        upload(g, p, c, (struct canvas_rect){0, 0, c->width, c->height});
    }
    p->stamp = stamp;
}

/* A layer drawn into in parts (a surface, a frame): the part the scene says changed. */
static void keep_drawn(struct gpu *g, struct gpu_picture *p, const struct canvas *c, struct canvas_rect changed) {
    if (has_picture(g, p, c)) {
        upload(g, p, c, changed);
    }
}

/* A layer nobody stamps (the wallpaper, the panel), at (x, y): where damage no window made lies over it. */
static void keep_under_damage(struct gpu *g, struct gpu_picture *p, const struct canvas *c, int32_t x, int32_t y,
                              const struct scene *s) {
    if (!has_picture(g, p, c)) {
        return;
    }
    for (uint32_t i = 0; i < s->damaged; i++) {
        if (s->origin[i] < 0) {
            struct canvas_rect d = s->damage[i];
            upload(g, p, c, (struct canvas_rect){d.x - x, d.y - y, d.w, d.h});
        }
    }
}

static void keep_window(struct gpu *g, uint32_t slot, struct scene *s) {
    const struct window *w = &s->window[slot];
    bool there = w->id != 0u;
    keep_stamped(g, &g->window[slot].shadow, there ? &w->shadow : NULL, w->shadow_stamp);
    keep_stamped(g, &g->window[slot].glass, there ? &w->glass : NULL, w->glass_stamp);
    keep_drawn(g, &g->window[slot].surface, there ? &w->surface : NULL, w->changed);
    keep_drawn(g, &g->window[slot].frame, there ? &w->frame : NULL, w->changed);
    scene_taken(s, slot);
}

/* The renderer's numbers for the scene's canvases, after all were kept in step. */
static void pictures_of(struct gpu *g, struct scene *s, struct scene_pictures *out) {
    keep_under_damage(g, &g->wallpaper, s->wallpaper, 0, 0, s);
    keep_under_damage(g, &g->panel, s->panel, s->panel_at.x, s->panel_at.y, s);
    out->wallpaper = g->wallpaper.number, out->panel = g->panel.number;
    for (uint32_t slot = 0; slot < SCENE_WINDOWS_MAX; slot++) {
        keep_window(g, slot, s);
        out->window[slot].shadow = g->window[slot].shadow.number;
        out->window[slot].glass = g->window[slot].glass.number;
        out->window[slot].surface = g->window[slot].surface.number;
        out->window[slot].frame = g->window[slot].frame.number;
    }
}

/* The damaged rectangles of the frame just drawn, into the scene's back buffer. */
static int read_damage(struct gpu *g, struct scene *s, uint32_t n) {
    int32_t parts[ACCEL_READ_PARTS][4];
    uint32_t most = n < ACCEL_READ_PARTS ? n : ACCEL_READ_PARTS;
    for (uint32_t i = 0; i < most; i++) {
        parts[i][0] = s->damage[i].x, parts[i][1] = s->damage[i].y, parts[i][2] = s->damage[i].w, parts[i][3] = s->damage[i].h;
    }
    return n <= ACCEL_READ_PARTS && accel_read_parts(g->renderer, (uint8_t *)s->back.px, (uint32_t)s->back.stride * 4u,
                                                     (const int32_t (*)[4])parts, most) == 0
               ? 0
               : accel_read(g->renderer, (uint8_t *)s->back.px, (uint32_t)s->back.stride * 4u);
}

/* The rectangle that holds every damaged one: the GPU draws inside it only (nothing else is read back). */
static struct canvas_rect all_damage(const struct scene *s, uint32_t n) {
    struct canvas_rect all = s->damage[0];
    for (uint32_t i = 1; i < n; i++) {
        all = rect_union(all, s->damage[i]);
    }
    return all;
}

int32_t gpu_compose(struct gpu *g, struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx) {
    static struct scene_pictures pictures;
    struct accel_list list;
    uint32_t n = scene_prepare(s);
    double from = now(), drawn, read;
    if (n == 0u) {
        return 0;
    }
    accel_list_init(&list, quads, ACCEL_QUADS_MAX, batches, ACCEL_BATCHES_MAX, s->back.width, s->back.height);
    pictures_of(g, s, &pictures);
    g->spent_pictures += now() - from, from = now();
    scene_list(s, &pictures, all_damage(s, n), &list);
    if (accel_frame(g->renderer, &list, 0xff000000u, &(struct accel_times){0}) != 0 || accel_finish(g->renderer) != 0) {
        return -1;
    }
    drawn = now();
    if (read_damage(g, s, n) != 0) {
        return -1;
    }
    read = now();
    g->spent_drawing += drawn - from, g->spent_reading += read - drawn;
    for (uint32_t i = 0; i < n; i++) {
        show(ctx, s->damage[i]);
    }
    scene_composed(s);
    g->frames++;
    return (int32_t)n;
}
