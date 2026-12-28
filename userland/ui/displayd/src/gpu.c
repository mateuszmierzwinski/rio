#include "gpu.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <unistd.h>

#include "accel_vk.h"
#include "effects.h"
#include "back_area.h"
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
           "%.2f pictures made), %.2f ms drawing, %.2f ms making it readable\n",
           (unsigned long long)g->frames, g->spent_pictures * 1e3 / frames, (double)g->uploads / frames,
           (double)g->uploaded_pixels / frames, (double)g->made / frames, g->spent_drawing * 1e3 / frames,
           g->spent_reading * 1e3 / frames);
    printf("displayd: frames small and plain enough for a processor: %llu\n", (unsigned long long)g->small_frames);
    printf("displayd: windows drawn from the lists their programs said: %llu (over all frames); %u glyphs and shapes kept, %u found no room\n",
           (unsigned long long)g->said_windows, g->atlas != NULL ? g->atlas->count : 0u,
           g->atlas != NULL ? g->atlas->refused : 0u);
    printf("displayd: programs' surfaces drawn from where they lie: %llu taken, %llu parts written out of the caches\n",
           (unsigned long long)g->shared, (unsigned long long)g->freshened);
    printf("displayd: of the drawing: %.2f ms recording the commands, %.2f ms handing them over, %.2f ms waiting for "
           "the GPU\n",
           g->spent_recording / frames, g->spent_handing / frames, g->spent_waiting / frames);
}

void gpu_report_windows(const struct gpu *g, const struct scene *s) {
    for (uint32_t i = 0; i < s->windows; i++) {
        uint32_t slot = s->order[i];
        const struct window *w = &s->window[slot];
        printf("displayd: window %u at %d,%d %dx%d: %s%s%s%s tab %d, surface %dx%d (picture %u, %dx%d), glass %u, "
               "patch %u (%dx%d), shape %u, shadow %u, frame %u, band %dx%d, middle pixel %08x\n",
               w->id, w->at.x, w->at.y, w->at.w, w->at.h, w->external ? "external " : "", w->opaque ? "opaque " : "",
               w->bare ? "bare " : "", scene_shaped_by_server(w, s->radius) ? "shaped" : "", w->tab.height,
               w->surface.width, w->surface.height, g->window[slot].surface.number, g->window[slot].surface.width,
               g->window[slot].surface.height, g->window[slot].glass.number, g->window[slot].patch.number,
               w->patch.width, w->patch.height, g->window[slot].shape.number, g->window[slot].shadow.number,
               g->window[slot].frame.number, scene_opaque_band(s, w).w, scene_opaque_band(s, w).h,
               w->surface.px != NULL ? w->surface.px[(w->at.h / 2) * w->surface.stride + w->at.w / 2] : 0u);
    }
}

void gpu_open(struct gpu *g, const struct back_area *back) {
    memset(g, 0, sizeof *g);
    g->back = back;
}

void gpu_share_surfaces(struct gpu *g, gpu_area_of area_of, void *ctx) {
    g->area_of = area_of, g->area_ctx = ctx;
}

/* The renderer, opened at the first frame: onto the back buffer's area when
 * there is one (the area is given to the GPU here, with all a processor
 * drew into it so far), with pictures of its own otherwise. */
static struct canvas_rect all_damage(const struct scene *s, uint32_t n);
static struct canvas_rect whole_tiles(struct canvas_rect r, const struct scene *s);
static int draw(struct gpu *g, const struct accel_list *list, struct canvas_rect in, bool covers);

/* The renderer opened onto the display card's two buffers: the default since 2026-12-28 (Matt, who
 * watched a film with it: smooth, no tearing). False, with the card let go, when DISPLAYD_NO_FLIP is
 * set or any step fails: the back buffer's way, copied to the screen, is taken then. */
static bool onto_the_displays_buffers(struct gpu *g, const struct scene *s) {
    if (getenv("DISPLAYD_NO_FLIP") != NULL || !flip_open(&g->flip, s->back.width, s->back.height)) {
        return false;
    }
    g->renderer = accel_open_onto_two(g->flip.buffer[0].dmabuf, g->flip.buffer[1].dmabuf, (uint32_t)s->back.width,
                                      (uint32_t)s->back.height, g->flip.pitch);
    if (g->renderer == NULL) {
        flip_close(&g->flip);
        return false;
    }
    g->flipping = true;
    return true;
}

bool gpu_shown(struct gpu *g, struct canvas *out) {
    uint32_t which = atomic_load(&g->flip_showing) & 1u;
    if (!g->flipping || !g->flipped_once || g->flip.buffer[which].map == NULL) {
        return false;
    }
    *out = (struct canvas){g->flip.buffer[which].map, g->flip.width, g->flip.height, (int32_t)(g->flip.pitch / 4u)};
    return true;
}

void gpu_stop_flipping(struct gpu *g) {
    if (g->flipping) {
        (void)accel_finish(g->renderer);
        flip_close(&g->flip);
        g->flipping = false, g->flipped_once = false;
    }
}

/* One frame by a flip: what changed in this frame and in the one before, drawn whole into the buffer
 * that is not on the screen (once the flip before was taken, so that buffer is free), and flipped
 * to. The first frame draws everything. -1 when the GPU or the card refuses. */
static int32_t flip_frame(struct gpu *g, struct scene *s, struct scene_pictures *pictures, struct accel_list *list,
                          uint32_t n) {
    struct canvas_rect whole = {0, 0, s->back.width, s->back.height};
    struct canvas_rect now_changed = whole_tiles(all_damage(s, n), s);
    struct canvas_rect in = g->flipped_once ? rect_union(now_changed, g->drawn_before) : whole;
    double from = now();
    (void)flip_wait(&g->flip, 50);
    accel_list_reset(list);
    scene_list(s, pictures, in, list);
    if (draw(g, list, in, true) != 0 || !flip_show(&g->flip, accel_drawn_into(g->renderer))) {
        return -1;
    }
    atomic_store(&g->flip_showing, accel_drawn_into(g->renderer));
    /* What the other buffer lacks when its turn comes: what changed in this frame; after the first
     * frame, everything (it has never been drawn into). */
    g->drawn_before = g->flipped_once ? now_changed : whole;
    g->flipped_once = true;
    g->spent_drawing += now() - from;
    scene_composed(s);
    g->frames++;
    return (int32_t)n;
}

static bool renderer_of(struct gpu *g, const struct scene *s) {
    int dmabuf;
    if (g->tried) {
        return g->renderer != NULL;
    }
    g->tried = true;
    /* Asked for once, here. It was asked for above the test, at every frame, and closed only the first
     * time: a descriptor a frame, the table of 1,024 full within seconds of the first GPU frame, and from
     * then on no program's surface could be shared (each asks for a descriptor too) and every changed
     * pixel was uploaded instead (2026-12-27). */
    (void)setenv("PVR_I_WANT_A_BROKEN_VULKAN_DRIVER", "1", 0); /* Mesa's word for this GPU's driver; RIO ships it patched and tested */
    if (onto_the_displays_buffers(g, s)) {
        fprintf(stderr, "displayd: the GPU draws into the display's two buffers, shown by flips\n");
        return true;
    }
    dmabuf = g->back != NULL ? back_area_for_gpu(g->back) : -1;
    if (dmabuf >= 0) {
        g->renderer = accel_open_onto(dmabuf, (uint32_t)s->back.width, (uint32_t)s->back.height,
                                      (uint32_t)s->back.stride * 4u);
        close(dmabuf);
    }
    if (g->renderer == NULL) {
        g->back = NULL; /* reading every frame back is slower than a processor composing it: only when asked */
        g->renderer = getenv("DISPLAYD_GPU_READ_BACK") != NULL
                          ? accel_open(true, (uint32_t)s->back.width, (uint32_t)s->back.height) : NULL;
    }
    fprintf(stderr, "displayd: the GPU draws %s\n", g->renderer == NULL ? "nothing: no back buffer it can share, or no renderer" : g->back != NULL
                ? "straight into the back buffer" : "into a picture of its own, read back");
    return g->renderer != NULL;
}

void gpu_close(struct gpu *g) {
    accel_close(g->renderer);
    memset(g, 0, sizeof *g);
}

#define ATLAS_SIDE 1024

static const char *const font_paths[CANVAS_FONTS] = {
    [CANVAS_FONT_GO] = "/usr/share/fonts/go/Go-Regular.ttf",
    [CANVAS_FONT_GO_BOLD] = "/usr/share/fonts/go/Go-Bold.ttf",
    [CANVAS_FONT_GO_MONO] = "/usr/share/fonts/go/Go-Mono.ttf",
    [CANVAS_FONT_INTER] = "/usr/share/fonts/inter/Inter-Medium.ttf",
};

/* A system font read whole and loaded; false when it is not installed. Its bytes are kept: the font points into them. */
static bool load_font(const char *path, struct canvas_font *font) {
    FILE *f = fopen(path, "rb");
    long bytes = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *ttf = bytes > 0 ? malloc((size_t)bytes) : NULL;
    bool ok = ttf != NULL && fseek(f, 0, SEEK_SET) == 0 && fread(ttf, 1, (size_t)bytes, f) == (size_t)bytes &&
              canvas_font_load(font, ttf, (size_t)bytes) == 0;
    if (f != NULL) {
        fclose(f);
    }
    if (!ok) {
        free(ttf);
    }
    return ok;
}

const struct canvas_font *const *gpu_fonts(struct gpu *g) {
    for (uint32_t i = 0; !g->fonts_looked_for && i < CANVAS_FONTS; i++) {
        g->font_of[i] = load_font(font_paths[i], &g->fonts[i]) ? &g->fonts[i] : NULL;
    }
    g->fonts_looked_for = true;
    return g->font_of;
}

/* What drawing said windows needs, made once: the fonts, the atlas and its picture. Without any of
 * them `said.atlas` stays NULL and said windows are drawn from their pixels. DISPLAYD_NO_SAID_LISTS
 * is the control. */
static void ready_for_said(struct gpu *g) {
    g->said_ready = true;
    (void)gpu_fonts(g);
    g->atlas = malloc(sizeof *g->atlas);
    g->atlas_bgra = calloc((size_t)ATLAS_SIDE * ATLAS_SIDE, 4);
    if (g->atlas == NULL || g->atlas_bgra == NULL || getenv("DISPLAYD_NO_SAID_LISTS") != NULL) {
        return;
    }
    canvas_atlas_init(g->atlas, malloc((size_t)ATLAS_SIDE * ATLAS_SIDE), ATLAS_SIDE);
    g->atlas_picture = accel_texture(g->renderer, ATLAS_SIDE, ATLAS_SIDE, g->atlas_bgra);
    if (g->atlas->coverage != NULL && g->atlas_picture != 0u) {
        g->said = (struct accel_from){.fonts = g->font_of, .font_count = CANVAS_FONTS, .atlas = g->atlas,
                                      .atlas_texture = g->atlas_picture};
    }
}

/* The atlas's rows that changed since they were last sent, as the picture the glyph shader samples. */
static void send_the_atlas(struct gpu *g) {
    const struct canvas_atlas *a = g->atlas;
    int32_t from = a != NULL ? a->changed_from : 0, to = a != NULL ? a->changed_to : 0;
    if (g->said.atlas == NULL || to <= from) {
        return;
    }
    for (size_t i = (size_t)from * ATLAS_SIDE; i < (size_t)to * ATLAS_SIDE; i++) {
        uint8_t v = a->coverage[i];
        g->atlas_bgra[i * 4u] = g->atlas_bgra[i * 4u + 1u] = g->atlas_bgra[i * 4u + 2u] = v;
        g->atlas_bgra[i * 4u + 3u] = 255;
    }
    (void)accel_texture_update(g->renderer, g->atlas_picture, 0, (uint32_t)from, ATLAS_SIDE, (uint32_t)(to - from),
                               g->atlas_bgra, ATLAS_SIDE * 4u);
    canvas_atlas_taken(g->atlas);
}

void gpu_said_lists(struct gpu *g, bool on) {
    g->said_off = !on;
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

/* A layer drawn into in parts (a surface, a frame): the parts the scene says changed. */
static void keep_drawn(struct gpu *g, struct gpu_picture *p, const struct canvas *c, const struct window *w) {
    if (!has_picture(g, p, c)) {
        return;
    }
    for (uint32_t i = 0; i < w->nchanged; i++) {
        upload(g, p, c, w->changed[i]);
    }
}

/* The parts of a shared surface its program drew: written out of the caches, for the GPU to read. */
static void freshen(struct gpu *g, const struct gpu_picture *p, const struct canvas *c, const struct window *w) {
    for (uint32_t i = 0; i < w->nchanged; i++) {
        struct canvas_rect part = rect_intersect(w->changed[i], (struct canvas_rect){0, 0, c->width, c->height});
        if (!rect_empty(part)) {
            named_area_fresh(p->shared_fd, p->shared_offset + (uint64_t)part.y * (uint64_t)c->stride * 4u,
                             (uint64_t)part.h * (uint64_t)c->stride * 4u);
            g->freshened++;
        }
    }
}

/* Why a program's surface is uploaded instead of drawn from where it lies: said a few times, not every
 * frame (an upload is milliseconds a frame, and nothing else tells that it is happening). */
static void say_not_shared(struct gpu *g, const struct canvas *c, const char *why) {
    if (g->not_shared_said < 4u) {
        g->not_shared_said++;
        printf("displayd: a surface of %dx%d (rows of %d) is not shared with the GPU: %s\n", c->width, c->height,
               c->stride, why);
    }
}

/* The surface as a picture that is its area's memory; false when it lies in none or the import fails. */
static bool share(struct gpu *g, struct gpu_picture *p, const struct canvas *c) {
    uint64_t offset = 0, inside = 0, bytes = (uint64_t)c->stride * 4u * (uint64_t)c->height;
    int fd = g->area_of != NULL && g->back != NULL ? g->area_of(g->area_ctx, c->px, &offset) : -1;
    int dmabuf = fd >= 0 ? named_area_for_gpu(fd, offset, bytes, &inside) : -1;
    if (dmabuf < 0) {
        say_not_shared(g, c, fd < 0 ? "it lies in no named area" : strerror(errno));
        return false;
    }
    drop(g, p);
    p->number = accel_texture_onto(g->renderer, dmabuf, (uint32_t)c->width, (uint32_t)c->height, inside,
                                   (uint32_t)c->stride * 4u);
    close(dmabuf);
    if (p->number == 0u) {
        say_not_shared(g, c, "the renderer did not take its memory");
    }
    p->width = c->width, p->height = c->height;
    p->shared = p->number != 0u ? c->px : NULL, p->shared_fd = fd, p->shared_offset = offset;
    g->shared += p->number != 0u;
    return p->number != 0u;
}

static bool is_shared_at(const struct gpu_picture *p, const struct canvas *c) {
    return p->number != 0u && p->shared == c->px && p->width == c->width && p->height == c->height;
}

static void swap_pictures(struct gpu_picture *a, struct gpu_picture *b) {
    struct gpu_picture was = *a;
    *a = *b, *b = was;
}

/* A program's surface: shared where it lies in a named area (the same
 * pixels as before: only what changed is written out of the caches; other
 * pixels or another size: shared anew), uploaded like any drawn layer
 * otherwise. */
static void keep_surface(struct gpu *g, struct gpu_picture *p, struct gpu_picture *before, const struct canvas *c,
                         const struct window *w) {
    bool there = c != NULL && c->px != NULL && c->width > 0 && c->height > 0;
    if (there && is_shared_at(before, c)) {
        swap_pictures(p, before); /* the program shows its two pictures in turn (REQ_SHOW) */
    }
    if (there && is_shared_at(p, c)) {
        freshen(g, p, c, w);
        return;
    }
    drop(g, before);
    if (p->shared != NULL && there) {
        swap_pictures(p, before); /* kept: its program may show it again */
    } else if (p->shared != NULL) {
        drop(g, p);
    }
    if (there && w->external && share(g, p, c)) {
        return;
    }
    keep_drawn(g, p, c, w);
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

/* The lens's patch: a small picture, sampled smoothly, uploaded whole each
 * time the scene made it anew (it is some thousands of pixels). */
static void keep_patch(struct gpu *g, struct gpu_picture *p, const struct canvas *c, uint32_t stamp) {
    if (c == NULL || c->px == NULL) {
        drop(g, p);
        return;
    }
    if (p->number != 0u && p->width == c->width && p->height == c->height) {
        if (p->stamp != stamp) {
            upload(g, p, c, (struct canvas_rect){0, 0, c->width, c->height});
        }
        p->stamp = stamp;
        return;
    }
    drop(g, p);
    p->number = accel_texture_smooth(g->renderer, (uint32_t)c->width, (uint32_t)c->height, (const uint8_t *)c->px);
    p->width = c->width, p->height = c->height, p->stamp = stamp;
    g->made++, g->uploaded_pixels += (uint64_t)c->width * (uint64_t)c->height;
}

static bool same_tab(const struct canvas_tab *a, const struct canvas_tab *b) {
    return a->width == b->width && a->height == b->height && a->flare == b->flare && a->corner == b->corner;
}

/* The window's shape as a picture of its size whose alpha is its outline:
 * drawn (as scene_compose cuts a glass) when the window's size, tab or
 * corners change, which is seldom. */
static void keep_shape(struct gpu *g, uint32_t slot, const struct window *w, int32_t radius) {
    struct gpu_picture *p = &g->window[slot].shape;
    struct canvas all = {NULL, w->at.w, w->at.h, w->at.w};
    if (p->number != 0u && p->width == w->at.w && p->height == w->at.h &&
        same_tab(&g->window[slot].shaped_for, &w->tab) && g->window[slot].shaped_radius == radius) {
        return;
    }
    drop(g, p);
    all.px = malloc((size_t)all.width * (size_t)all.height * sizeof *all.px);
    if (all.px == NULL) {
        return;
    }
    canvas_fill(&all, (struct canvas_rect){0, 0, all.width, all.height}, 0xffffffffu);
    if (w->tab.height > 0) {
        canvas_tab_shape(&all, &w->tab, radius);
    } else {
        canvas_round_corners(&all, radius);
    }
    make(g, p, &all);
    g->window[slot].shaped_for = w->tab, g->window[slot].shaped_radius = radius;
    free(all.px);
}

/* A window's glass: the whole one of scene_compose's, or what the renderer makes it from. */
static void keep_glass(struct gpu *g, uint32_t slot, const struct scene *s) {
    const struct window *w = &s->window[slot];
    bool lens = w->id != 0u && !w->bare;
    keep_stamped(g, &g->window[slot].glass, lens && !s->patches_only ? &w->glass : NULL, w->glass_stamp);
    keep_patch(g, &g->window[slot].patch, lens && s->patches_only ? &w->patch : NULL, w->glass_stamp);
    if (lens && s->patches_only) {
        keep_shape(g, slot, w, s->radius);
    } else {
        drop(g, &g->window[slot].shape);
    }
}

static void keep_window(struct gpu *g, uint32_t slot, struct scene *s) {
    const struct window *w = &s->window[slot];
    bool there = w->id != 0u;
    keep_stamped(g, &g->window[slot].shadow, there ? &w->shadow : NULL, w->shadow_stamp);
    keep_glass(g, slot, s);
    /* A window drawn from its said list has no picture to keep in step, unless the list names its pixels. */
    bool said = there && w->said != NULL && g->said.atlas != NULL && !g->said_off;
    bool pictured = there && (!said || w->said_pixels);
    g->said_windows += said ? 1u : 0u;
    keep_surface(g, &g->window[slot].surface, &g->window[slot].surface_before, pictured ? &w->surface : NULL, w);
    keep_stamped(g, &g->window[slot].frame, there ? &w->frame : NULL, w->frame_stamp);
    scene_taken(s, slot);
}

/* The panel: said and lists drawn, only its glass is a picture, whole again when it was drawn again;
 * otherwise its pixels, all of them once after a stretch of being said (they were not kept meanwhile). */
static void keep_the_panel(struct gpu *g, const struct scene *s, struct scene_pictures *out) {
    bool listed = s->panel_said != NULL && s->panel_glass != NULL && out->said != NULL;
    out->panel_glass = 0u;
    if (listed) {
        keep_stamped(g, &g->panel_glass, s->panel_glass, s->panel_glass_stamp);
        out->panel_glass = g->panel_glass.number;
    } else if (g->panel_listed && has_picture(g, &g->panel, s->panel)) {
        upload(g, &g->panel, s->panel, (struct canvas_rect){0, 0, s->panel->width, s->panel->height});
    } else {
        keep_under_damage(g, &g->panel, s->panel, s->panel_at.x, s->panel_at.y, s);
    }
    g->panel_listed = out->panel_glass != 0u;
}

/* The renderer's numbers for the scene's canvases, after all were kept in step. */
static void pictures_of(struct gpu *g, struct scene *s, struct scene_pictures *out) {
    if (!g->said_ready) {
        ready_for_said(g);
    }
    out->said = g->said.atlas != NULL && !g->said_off ? &g->said : NULL;
    keep_under_damage(g, &g->wallpaper, s->wallpaper, 0, 0, s);
    keep_the_panel(g, s, out);
    out->wallpaper = g->wallpaper.number, out->panel = g->panel.number;
    for (uint32_t slot = 0; slot < SCENE_WINDOWS_MAX; slot++) {
        keep_window(g, slot, s);
        out->window[slot].shadow = g->window[slot].shadow.number;
        out->window[slot].glass = g->window[slot].glass.number;
        out->window[slot].patch = g->window[slot].patch.number;
        out->window[slot].shape = g->window[slot].shape.number;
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

/* `r` grown to whole tiles of 32 pixels and kept on the screen: what the GPU is asked to draw in. */
static struct canvas_rect whole_tiles(struct canvas_rect r, const struct scene *s) {
    int32_t x0 = r.x & ~31, y0 = r.y & ~31, x1 = (r.x + r.w + 31) & ~31, y1 = (r.y + r.h + 31) & ~31;
    x1 = x1 > s->back.width ? s->back.width : x1, y1 = y1 > s->back.height ? s->back.height : y1;
    return (struct canvas_rect){x0, y0, x1 - x0, y1 - y0};
}

/* The frame drawn inside `in`: straight into the back buffer, or into the renderer's picture. */
static int draw(struct gpu *g, const struct accel_list *list, struct canvas_rect in, bool covers) {
    struct accel_times t = {0, 0, 0};
    double from;
    int rc;
    send_the_atlas(g); /* glyphs the list just asked for, before the frame that samples them */
    rc = g->back != NULL || g->flipping ? accel_frame_in(g->renderer, list, in.x, in.y, in.w, in.h, covers, &t)
                         : accel_frame(g->renderer, list, 0xff000000u, &t);
    g->spent_recording += t.listed, g->spent_handing += t.handed + t.waited;
    from = now();
    rc = rc != 0 ? rc : accel_finish(g->renderer);
    g->spent_waiting += (now() - from) * 1e3;
    return rc;
}

/* What was drawn inside `in`, where the scene's back buffer is read: made fresh there, or copied there. */
static int into_the_back_buffer(struct gpu *g, struct scene *s, struct canvas_rect in, uint32_t n) {
    if (g->back != NULL) {
        back_area_fresh(g->back, (uint64_t)in.y * (uint64_t)s->back.stride * 4u,
                        (uint64_t)in.h * (uint64_t)s->back.stride * 4u);
        return 0;
    }
    return read_damage(g, s, n);
}

/* The scene as a list for the damaged parts, which lie in `in`. When they
 * fill most of it, all of `in` is drawn and nothing of what is there need be
 * loaded (true); when they are small parts far apart, each is drawn with a
 * clip of its own over what is there (false). */
static bool list_the_damage(const struct scene *s, const struct scene_pictures *p, uint32_t n, struct canvas_rect in,
                            struct accel_list *l) {
    int64_t parts = 0;
    for (uint32_t i = 0; i < n; i++) {
        parts += (int64_t)s->damage[i].w * s->damage[i].h;
    }
    accel_list_reset(l);
    if (parts * 3 >= (int64_t)in.w * in.h * 2) {
        scene_list(s, p, in, l);
        return true;
    }
    for (uint32_t i = 0; i < n; i++) {
        scene_list(s, p, s->damage[i], l);
    }
    return false;
}

/* A frame a processor composes faster than the GPU is asked: a key in a
 * terminal is a few thousand pixels inside one window, and a GPU frame costs
 * some six milliseconds before its first pixel (the commands, the hand-over,
 * the wait). The scene says when a frame is that small and that plain. */
#define SMALL_FRAME_PIXELS 48000

struct small_show {
    struct gpu *g;
    const struct scene *s;
    void (*show)(void *ctx, struct canvas_rect r);
    void *ctx;
};

/* A rectangle a processor just composed into the back buffer, which the GPU
 * shares: written out of the caches, so that what the GPU loads and draws
 * over later is this and nothing older, then shown. */
static void out_of_the_caches_and_shown(void *ctx, struct canvas_rect r) {
    const struct small_show *to = ctx;
    back_area_fresh(to->g->back, (uint64_t)r.y * (uint64_t)to->s->back.stride * 4u,
                    (uint64_t)r.h * (uint64_t)to->s->back.stride * 4u);
    to->show(to->ctx, r);
}

static int32_t small_frame(struct gpu *g, struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx) {
    struct small_show to = {g, s, show, ctx};
    g->small_frames++;
    return (int32_t)scene_compose_plain(s, out_of_the_caches_and_shown, &to);
}

int32_t gpu_compose(struct gpu *g, struct scene *s, void (*show)(void *ctx, struct canvas_rect r), void *ctx) {
    static struct scene_pictures pictures;
    struct accel_list list;
    struct canvas_rect in;
    bool covers;
    double from, drawn;
    uint32_t n;
    if (!renderer_of(g, s)) {
        return -1;
    }
    scene_patches_only(s, getenv("DISPLAYD_GPU_WHOLE_GLASS") == NULL); /* the control: glass made on a processor */
    n = scene_prepare(s);
    if (n == 0u) {
        return 0;
    }
    from = now();
    if (!g->said_ready) {
        ready_for_said(g);
        scene_set_fonts(s, gpu_fonts(g), CANVAS_FONTS);
    }
    if (g->said_off || g->said.atlas == NULL) {
        (void)scene_paint_said(s); /* drawn from their pixels: the pixels are made */
    }
    /* A window whose program drew no pixels is not composed by a processor: its small frames are the GPU's too. */
    if (g->back != NULL && !g->flipping && scene_small_and_plain(s, SMALL_FRAME_PIXELS) && !scene_has_unpainted(s) &&
        getenv("DISPLAYD_GPU_EVERY_FRAME") == NULL) {
        return small_frame(g, s, show, ctx);
    }
    in = whole_tiles(all_damage(s, n), s);
    accel_list_init(&list, quads, ACCEL_QUADS_MAX, batches, ACCEL_BATCHES_MAX, s->back.width, s->back.height);
    pictures_of(g, s, &pictures);
    g->spent_pictures += now() - from, from = now();
    if (g->flipping) {
        return flip_frame(g, s, &pictures, &list, n);
    }
    covers = list_the_damage(s, &pictures, n, in, &list);
    if (draw(g, &list, in, covers) != 0) {
        return -1;
    }
    drawn = now();
    if (into_the_back_buffer(g, s, in, n) != 0) {
        return -1;
    }
    g->spent_drawing += drawn - from, g->spent_reading += now() - drawn;
    for (uint32_t i = 0; i < n; i++) {
        show(ctx, s->damage[i]);
    }
    scene_composed(s);
    g->frames++;
    return (int32_t)n;
}
