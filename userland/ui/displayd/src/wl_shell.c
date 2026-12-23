/* wl_shell — xdg_wm_base and its surfaces (plan E4.8): a toplevel is
 * configured at its first commit (any size it likes: the server frames it),
 * shown once it has acknowledged that and committed a buffer, titled by
 * set_title. Popups are not offered yet (GTK's menus, E4.9): one is dismissed
 * as soon as it is made. */
#include <string.h>
#include <wayland-server.h>

#include "chrome.h"
#include "wl_server.h"
#include "xdg-shell-server-protocol.h"

#define WM_BASE_VERSION 3

static void destroy_request(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wl_resource_destroy(r);
}

/* ── xdg_toplevel ──────────────────────────────────────────────────────── */

static void set_title(struct wl_client *c, struct wl_resource *r, const char *title) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c;
    if (s == NULL) {
        return; /* its surface is gone */
    }
    strncpy(s->title, title, WLS_TITLE_MAX - 1u);
    s->title[WLS_TITLE_MAX - 1u] = '\0';
    wls_surface_titled(s);
}

static void ignore_string(struct wl_client *c, struct wl_resource *r, const char *v) { (void)c, (void)r, (void)v; }

static void ignore_resource(struct wl_client *c, struct wl_resource *r, struct wl_resource *v) {
    (void)c, (void)r, (void)v;
}

static void ignore_menu(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial,
                        int32_t x, int32_t y) {
    (void)c, (void)r, (void)seat, (void)serial, (void)x, (void)y;
}

/* The program asks to be moved: a title bar it draws itself was pressed. The
 * server's drag starts, if the window manager agrees (wm_begin_drag). */
static void move(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c, (void)seat, (void)serial;
    if (s != NULL) {
        wls_shell_move(s);
    }
}

static void ignore_resize(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial,
                          uint32_t edges) {
    (void)c, (void)r, (void)seat, (void)serial, (void)edges;
}

static void ignore_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) {
    (void)c, (void)r, (void)w, (void)h;
}

static void ignore_state(struct wl_client *c, struct wl_resource *r) { (void)c, (void)r; }

static void set_maximized(struct wl_client *c, struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c;
    if (s != NULL) {
        wls_shell_zoom(s, true);
    }
}

static void unset_maximized(struct wl_client *c, struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c;
    if (s != NULL) {
        wls_shell_zoom(s, false);
    }
}

static const struct xdg_toplevel_interface toplevel_impl = {
    .destroy = destroy_request, .set_parent = ignore_resource, .set_title = set_title,
    .set_app_id = ignore_string, .show_window_menu = ignore_menu, .move = move, .resize = ignore_resize,
    .set_max_size = ignore_size, .set_min_size = ignore_size, .set_maximized = set_maximized,
    .unset_maximized = unset_maximized, .set_fullscreen = ignore_resource, .unset_fullscreen = ignore_state,
    .set_minimized = ignore_state,
};

/* The toplevel gone: its window leaves the screen; the surface may be given
 * another role later. */
static void toplevel_gone(struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    if (s == NULL) {
        return;
    }
    wls_surface_unmap(s);
    s->toplevel = NULL, s->configured = false;
}

/* ── xdg_surface ───────────────────────────────────────────────────────── */

static void get_toplevel(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    struct wl_resource *t;
    if (s == NULL) {
        wl_resource_post_error(r, XDG_WM_BASE_ERROR_DEFUNCT_SURFACES, "the surface is gone");
        return;
    }
    if (s->toplevel != NULL) {
        wl_resource_post_error(r, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED, "the surface has a role already");
        return;
    }
    t = wl_resource_create(c, &xdg_toplevel_interface, wl_resource_get_version(r), id);
    if (t == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(t, &toplevel_impl, s, toplevel_gone);
    s->toplevel = t;
}

static void popup_destroy(struct wl_client *c, struct wl_resource *r) { destroy_request(c, r); }

static void popup_grab(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial) {
    (void)c, (void)r, (void)seat, (void)serial;
}

static void popup_reposition(struct wl_client *c, struct wl_resource *r, struct wl_resource *pos, uint32_t token) {
    (void)c, (void)r, (void)pos, (void)token;
}

static const struct xdg_popup_interface popup_impl = {
    .destroy = popup_destroy, .grab = popup_grab, .reposition = popup_reposition,
};

/* Popups are not offered yet: made, and dismissed at once. */
static void get_popup(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *parent,
                      struct wl_resource *positioner) {
    struct wl_resource *p = wl_resource_create(c, &xdg_popup_interface, wl_resource_get_version(r), id);
    (void)parent, (void)positioner;
    if (p == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(p, &popup_impl, NULL, NULL);
    xdg_popup_send_popup_done(p);
}

/* Where in the surface the window itself is (inside a drawn shadow): taken
 * at the next commit. A size of zero or less is the protocol's error. */
static void set_window_geometry(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w,
                                int32_t h) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c;
    if (w <= 0 || h <= 0) {
        wl_resource_post_error(r, XDG_SURFACE_ERROR_INVALID_SIZE, "window geometry of %dx%d", w, h);
        return;
    }
    if (s != NULL) {
        s->pending_geometry = (struct canvas_rect){x, y, w, h};
    }
}

static void ack_configure(struct wl_client *c, struct wl_resource *r, uint32_t serial) {
    (void)c, (void)r, (void)serial;
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = destroy_request, .get_toplevel = get_toplevel, .get_popup = get_popup,
    .set_window_geometry = set_window_geometry, .ack_configure = ack_configure,
};

static void xdg_surface_gone(struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    if (s != NULL) {
        s->xdg_surface = NULL;
    }
}

/* ── xdg_positioner (kept for popups' sake; nothing reads it yet) ───────── */

static void pos_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) { ignore_size(c, r, w, h); }

static void pos_rect(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)c, (void)r, (void)x, (void)y, (void)w, (void)h;
}

static void pos_uint(struct wl_client *c, struct wl_resource *r, uint32_t v) { (void)c, (void)r, (void)v; }

static void pos_configure(struct wl_client *c, struct wl_resource *r, uint32_t serial) {
    pos_uint(c, r, serial);
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy = destroy_request, .set_size = pos_size, .set_anchor_rect = pos_rect, .set_anchor = pos_uint,
    .set_gravity = pos_uint, .set_constraint_adjustment = pos_uint, .set_offset = ignore_size,
    .set_reactive = ignore_state, .set_parent_size = pos_size, .set_parent_configure = pos_configure,
};

/* ── xdg_wm_base ───────────────────────────────────────────────────────── */

static void create_positioner(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *p = wl_resource_create(c, &xdg_positioner_interface, wl_resource_get_version(r), id);
    if (p == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(p, &positioner_impl, NULL, NULL);
}

static void get_xdg_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface) {
    struct wls_surface *s = wl_resource_get_user_data(surface);
    struct wl_resource *x;
    if (s->xdg_surface != NULL) {
        wl_resource_post_error(r, XDG_WM_BASE_ERROR_ROLE, "the surface has an xdg_surface already");
        return;
    }
    x = wl_resource_create(c, &xdg_surface_interface, wl_resource_get_version(r), id);
    if (x == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(x, &xdg_surface_impl, s, xdg_surface_gone);
    s->xdg_surface = x;
}

static void pong(struct wl_client *c, struct wl_resource *r, uint32_t serial) { pos_uint(c, r, serial); }

static const struct xdg_wm_base_interface wm_base_impl = {
    .destroy = destroy_request, .create_positioner = create_positioner, .get_xdg_surface = get_xdg_surface,
    .pong = pong,
};

static void bind_wm_base(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *r = wl_resource_create(c, &xdg_wm_base_interface, (int)version, id);
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(r, &wm_base_impl, data, NULL);
}

/* A toplevel's first commit (before it has a buffer): told it may be any
 * size, inactive, then the surface's configure with a serial to ack. */
void wls_shell_first_commit(struct wls_surface *s) {
    struct wl_array states;
    if (s->toplevel == NULL || s->xdg_surface == NULL || s->configured) {
        return;
    }
    wl_array_init(&states);
    xdg_toplevel_send_configure(s->toplevel, 0, 0, &states);
    wl_array_release(&states);
    xdg_surface_send_configure(s->xdg_surface, wl_display_next_serial(s->server->display));
    s->configured = true;
}

#define ZOOM_MARGIN 16
#define ZOOM_LEFT 140 /* right of the desktop's icons */

/* The free part of the screen a zoomed window fills: right of the desktop's
 * icons, left of the panel, inside a margin. */
static struct canvas_rect zoom_area(const struct scene *sc) {
    int32_t right = sc->panel != NULL ? sc->panel_at.x - ZOOM_MARGIN : sc->back.width - ZOOM_MARGIN;
    return (struct canvas_rect){ZOOM_LEFT, ZOOM_MARGIN, right - ZOOM_LEFT, sc->back.height - 2 * ZOOM_MARGIN};
}

/* The toplevel told its size (below the tab) and whether it is maximized,
 * with a surface configure for it to ack. */
static void configure_toplevel(struct wls_surface *s, int32_t width, int32_t height, bool maximized) {
    struct wl_array states;
    wl_array_init(&states);
    if (maximized) {
        uint32_t *state = wl_array_add(&states, sizeof *state);
        if (state != NULL) {
            *state = XDG_TOPLEVEL_STATE_MAXIMIZED;
        }
    }
    xdg_toplevel_send_configure(s->toplevel, width, height, &states);
    wl_array_release(&states);
    xdg_surface_send_configure(s->xdg_surface, wl_display_next_serial(s->server->display));
}

/* Zoomed to the free part of the screen, or back to its size and place. The
 * client draws at the size asked; the window takes it at its next commit. */
void wls_shell_zoom(struct wls_surface *s, bool zoom) {
    struct canvas_rect at, area = zoom_area(s->server->scene);
    if (s->toplevel == NULL || s->xdg_surface == NULL || s->zoomed == zoom ||
        scene_place(s->server->scene, s->scene_id, &at) != 0) {
        return;
    }
    s->zoomed = zoom;
    if (zoom) {
        s->before = at;
        scene_move(s->server->scene, s->scene_id, area.x, area.y);
        configure_toplevel(s, area.w, area.h - wls_title_rows(s), true);
    } else {
        scene_move(s->server->scene, s->scene_id, s->before.x, s->before.y);
        configure_toplevel(s, s->before.w, s->before.h - wls_title_rows(s), false);
    }
}

/* A window that just opened is kept where its title bar can be reached
 * (Matt, 2026-12-23: GTK's Widget Factory opened wider than the screen, its
 * close button off the edge): one too large for the free part of the screen
 * is zoomed to it, one that only hangs out of it is moved in. */
void wls_shell_keep_on_screen(struct wls_surface *s) {
    struct canvas_rect at, area = zoom_area(s->server->scene);
    if (s->toplevel == NULL || scene_place(s->server->scene, s->scene_id, &at) != 0) {
        return;
    }
    if (at.w > area.w || at.h > area.h) {
        wls_shell_zoom(s, true);
    } else if (at.x + at.w > area.x + area.w || at.y + at.h > area.y + area.h) {
        int32_t x = at.x + at.w > area.x + area.w ? area.x + area.w - at.w : at.x;
        int32_t y = at.y + at.h > area.y + area.h ? area.y + area.h - at.h : at.y;
        scene_move(s->server->scene, s->scene_id, x, y);
    }
}

/* Told again how it is, after something it does not see changed (its
 * decoration mode): any size it likes, or the zoomed area while zoomed. */
void wls_shell_reconfigure(struct wls_surface *s) {
    struct canvas_rect area = zoom_area(s->server->scene);
    if (s->toplevel == NULL || s->xdg_surface == NULL || !s->configured) {
        return; /* its first commit configures it */
    }
    if (s->zoomed) {
        configure_toplevel(s, area.w, area.h - wls_title_rows(s), true);
    } else {
        configure_toplevel(s, 0, 0, false);
    }
}

void wls_shell_move(struct wls_surface *s) {
    struct wls *w = s->server;
    if (s->scene_id != 0 && w->begin_move != NULL) {
        (void)w->begin_move(w->move_ctx, s->scene_id);
    }
}

/* The client asked, by the server's close button, to close its toplevel. */
void wls_shell_close(struct wls_surface *s) {
    if (s->toplevel != NULL) {
        xdg_toplevel_send_close(s->toplevel);
    }
}

int wls_shell_init(struct wls *w) {
    return wl_global_create(w->display, &xdg_wm_base_interface, WM_BASE_VERSION, w, bind_wm_base) != NULL ? 0 : -1;
}
