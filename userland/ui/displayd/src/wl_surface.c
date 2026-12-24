/* wl_surface — wl_compositor, its surfaces and regions (plan E4.8). A commit
 * copies the damaged part of the attached shm buffer into the window's own
 * surface, under the title bar, and releases the buffer at once. */
#include <stdlib.h>
#include <string.h>
#include <wayland-server.h>

#include "chrome.h"
#include "rects.h"
#include "wl_server.h"

#define COMPOSITOR_VERSION 5
#define SIDE_MAX 4096 /* a buffer wider or taller than this is not shown */
#define CASCADE 32
#define FIRST_X 200
#define FIRST_Y 100

static void unlink_resource(struct wl_resource *r) { wl_list_remove(wl_resource_get_link(r)); }

static bool content_alloc(struct canvas *c, int32_t w, int32_t h) {
    c->px = calloc((size_t)w * (size_t)h, sizeof *c->px);
    c->width = w, c->height = h, c->stride = w;
    return c->px != NULL;
}

static void content_free(struct canvas *c) {
    free(c->px);
    *c = (struct canvas){0};
}

/* ── the window ─────────────────────────────────────────────────────────── */

static struct canvas_rect place_for(struct wls *w, int32_t width, int32_t height) {
    int32_t step = (int32_t)(w->placed++ % 8u) * CASCADE;
    return (struct canvas_rect){FIRST_X + step, FIRST_Y + step, width, height};
}

int32_t wls_title_rows(const struct wls_surface *s) {
    return s->undecorated ? 0 : CHROME_TITLE_HEIGHT;
}

void wls_surface_titled(struct wls_surface *s) {
    if (s->scene_id != 0 && !s->undecorated) {
        chrome_refresh(s->server->scene, s->scene_id, s->server->font, s->title, s->toplevel != NULL, NULL);
    }
}

/* Its decoration mode changed: a window already on the screen is taken off,
 * and its next commit (the configure the change sends asks for one) puts it
 * back with or without its tab. */
void wls_surface_decoration_changed(struct wls_surface *s) {
    if (s->scene_id != 0) {
        wls_surface_unmap(s);
    }
}

void wls_surface_unmap(struct wls_surface *s) {
    if (s->scene_id != 0) {
        scene_close(s->server->scene, s->scene_id);
        s->scene_id = 0;
    }
    content_free(&s->content);
    wls_seat_forget(s->server, s);
}

/* The window's surface made `width` x `height` below its title bar: opened,
 * or resized, in the scene. False when it could not be. */
static bool fit_window(struct wls_surface *s, int32_t width, int32_t height) {
    struct canvas fresh;
    bool opened = false;
    int32_t h = height + wls_title_rows(s);
    if (s->scene_id != 0 && s->content.width == width && s->content.height == h) {
        return true;
    }
    if (!content_alloc(&fresh, width, h)) {
        return false;
    }
    if (s->scene_id == 0) {
        s->scene_id = scene_open_on(s->server->scene, place_for(s->server, width, h), fresh, true);
        if (s->undecorated) {
            scene_set_bare(s->server->scene, s->scene_id);
        }
        opened = true;
    } else if (scene_resize(s->server->scene, s->scene_id, fresh) != 0) {
        content_free(&fresh);
        return false;
    }
    content_free(&s->content);
    s->content = fresh;
    wls_surface_titled(s);
    if (opened && s->scene_id != 0) {
        wls_shell_keep_on_screen(s);
    }
    return s->scene_id != 0;
}

/* Rows of the buffer's damaged part into the window, opaque where the format
 * has no alpha. ARGB8888 is premultiplied, as the scene's pixels are. */
static void copy_rows(struct wls_surface *s, const uint8_t *px, int32_t stride, bool opaque, struct canvas_rect r) {
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        const uint32_t *from = (const uint32_t *)(px + (size_t)y * (size_t)stride) + r.x;
        uint32_t *to = s->content.px + (size_t)(y + wls_title_rows(s)) * (size_t)s->content.stride + r.x;
        for (int32_t x = 0; x < r.w; x++) {
            to[x] = opaque ? from[x] | 0xff000000u : from[x];
        }
    }
}

/* The damage, clipped to the buffer; all of it when none was given. */
static struct canvas_rect damaged(const struct wls_surface *s, int32_t width, int32_t height) {
    struct canvas_rect all = {0, 0, width, height}, d = s->pending_damage;
    if (d.w <= 0 || d.h <= 0 || s->scene_id == 0) {
        return all;
    }
    return rect_intersect(all, d);
}

/* The committed buffer shown: its pixels copied, the scene told, the buffer let go. */
static void show_buffer(struct wls_surface *s, struct wl_resource *buffer) {
    struct wl_shm_buffer *shm = wl_shm_buffer_get(buffer);
    int32_t width = shm != NULL ? wl_shm_buffer_get_width(shm) : 0;
    int32_t height = shm != NULL ? wl_shm_buffer_get_height(shm) : 0;
    struct canvas_rect r;
    bool opaque = shm != NULL && wl_shm_buffer_get_format(shm) == WL_SHM_FORMAT_XRGB8888;
    if (width <= 0 || height <= 0 || width > SIDE_MAX || height > SIDE_MAX || !fit_window(s, width, height)) {
        wl_buffer_send_release(buffer);
        return;
    }
    r = damaged(s, width, height);
    wl_shm_buffer_begin_access(shm);
    copy_rows(s, wl_shm_buffer_get_data(shm), wl_shm_buffer_get_stride(shm), opaque, r);
    wl_shm_buffer_end_access(shm);
    wl_buffer_send_release(buffer);
    scene_window_changed(s->server->scene, s->scene_id,
                         (struct canvas_rect){r.x, r.y + wls_title_rows(s), r.w, r.h});
}

/* The window geometry set since the last commit, taken; a bare window then
 * takes the pointer only there. */
static void take_geometry(struct wls_surface *s) {
    if (s->pending_geometry.w > 0) {
        s->geometry = s->pending_geometry;
        s->pending_geometry = (struct canvas_rect){0};
    }
    if (s->undecorated && s->scene_id != 0 && s->geometry.w > 0) {
        scene_set_inner(s->server->scene, s->scene_id, s->geometry);
    }
}

void wls_surface_commit(struct wls_surface *s) {
    wls_shell_first_commit(s);
    if (s->attached && s->pending_buffer == NULL) { /* a NULL attach, or the buffer went */
        wls_surface_unmap(s);
    } else if (s->attached && s->toplevel != NULL && s->configured) {
        show_buffer(s, s->pending_buffer);
    } else if (s->attached) {
        wl_buffer_send_release(s->pending_buffer); /* no role yet: nothing to show it in */
    }
    take_geometry(s);
    wl_list_insert_list(&s->frames, &s->pending_frames);
    wl_list_init(&s->pending_frames);
    if (s->pending_buffer != NULL) {
        wl_list_remove(&s->buffer_gone.link);
    }
    s->attached = false, s->pending_buffer = NULL, s->pending_damage = (struct canvas_rect){0};
}

/* ── wl_surface's requests ─────────────────────────────────────────────── */

static void destroy_request(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wl_resource_destroy(r);
}

/* The pending buffer destroyed before its commit: nothing is shown from it. */
static void on_buffer_gone(struct wl_listener *l, void *data) {
    struct wls_surface *s = wl_container_of(l, s, buffer_gone);
    (void)data;
    wl_list_remove(&s->buffer_gone.link);
    s->pending_buffer = NULL;
}

static void attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *buffer, int32_t x, int32_t y) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c, (void)x, (void)y;
    if (s->pending_buffer != NULL) {
        wl_list_remove(&s->buffer_gone.link);
    }
    s->pending_buffer = buffer, s->attached = true;
    if (buffer != NULL) {
        s->buffer_gone.notify = on_buffer_gone;
        wl_resource_add_destroy_listener(buffer, &s->buffer_gone);
    }
}

static void damage_buffer(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    struct canvas_rect d = {x, y, w, h};
    (void)c;
    s->pending_damage = rect_union(s->pending_damage, d);
}

static void frame(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    struct wl_resource *cb = wl_resource_create(c, &wl_callback_interface, 1, id);
    if (cb == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(cb, NULL, NULL, unlink_resource);
    wl_list_insert(s->pending_frames.prev, wl_resource_get_link(cb));
}

static void ignore_region(struct wl_client *c, struct wl_resource *r, struct wl_resource *region) {
    (void)c, (void)r, (void)region;
}

static void commit(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wls_surface_commit(wl_resource_get_user_data(r));
}

static void ignore_int(struct wl_client *c, struct wl_resource *r, int32_t v) { (void)c, (void)r, (void)v; }

static void ignore_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) {
    (void)c, (void)r, (void)x, (void)y;
}

static const struct wl_surface_interface surface_impl = {
    .destroy = destroy_request, .attach = attach, .damage = damage_buffer, .frame = frame,
    .set_opaque_region = ignore_region, .set_input_region = ignore_region, .commit = commit,
    .set_buffer_transform = ignore_int, .set_buffer_scale = ignore_int, .damage_buffer = damage_buffer,
    .offset = ignore_offset,
};

/* Callbacks still waiting die with their surface. */
static void drop_callbacks(struct wl_list *list) {
    struct wl_resource *cb, *next;
    wl_resource_for_each_safe (cb, next, list) {
        wl_resource_destroy(cb);
    }
}

/* Role objects outliving their surface (a client's objects go in any order
 * when it disconnects) are told it is gone: their handlers then do nothing. */
static void detach_roles(struct wls_surface *s) {
    if (s->decoration != NULL) {
        wl_resource_set_user_data(s->decoration, NULL);
    }
    if (s->toplevel != NULL) {
        wl_resource_set_user_data(s->toplevel, NULL);
    }
    if (s->xdg_surface != NULL) {
        wl_resource_set_user_data(s->xdg_surface, NULL);
    }
}

static void surface_gone(struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    detach_roles(s);
    wls_surface_unmap(s);
    unlink_resource(r);
    drop_callbacks(&s->frames);
    drop_callbacks(&s->pending_frames);
    if (s->pending_buffer != NULL) {
        wl_list_remove(&s->buffer_gone.link);
    }
    free(s);
}

/* ── wl_compositor ──────────────────────────────────────────────────────── */

static struct wls_surface *new_surface(struct wls *w) {
    struct wls_surface *s = calloc(1, sizeof *s);
    if (s != NULL) {
        s->server = w;
        wl_list_init(&s->frames);
        wl_list_init(&s->pending_frames);
    }
    return s;
}

static void create_surface(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wls *w = wl_resource_get_user_data(r);
    struct wls_surface *s = new_surface(w);
    if (s != NULL) {
        s->resource = wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(r), id);
    }
    if (s == NULL || s->resource == NULL) {
        free(s);
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(s->resource, &surface_impl, s, surface_gone);
    wl_list_insert(&w->surfaces, wl_resource_get_link(s->resource));
}

static void region_add(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)c, (void)r, (void)x, (void)y, (void)w, (void)h;
}

static const struct wl_region_interface region_impl = {
    .destroy = destroy_request, .add = region_add, .subtract = region_add,
};

static void create_region(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *region = wl_resource_create(c, &wl_region_interface, 1, id);
    (void)r;
    if (region == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(region, &region_impl, NULL, NULL);
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = create_surface, .create_region = create_region,
};

static void bind_compositor(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *r = wl_resource_create(c, &wl_compositor_interface, (int)version, id);
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(r, &compositor_impl, data, NULL);
}

int wls_compositor_init(struct wls *w) {
    return wl_global_create(w->display, &wl_compositor_interface, COMPOSITOR_VERSION, w, bind_compositor) != NULL
               ? 0
               : -1;
}
