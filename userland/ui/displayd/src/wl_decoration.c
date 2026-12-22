/* wl_decoration — zxdg_decoration_manager_v1 (plan E4.3; Matt's decision of
 * 2026-12-22: a program that draws its own title bar keeps it, and the
 * server then draws no tab).
 *
 * A toplevel says which it wants: client_side makes its window bare (no tab,
 * no glass, no shadow; GTK's header-bar windows, through RIO's GTK patch),
 * server_side, or no mode at all, keeps the server's tab — as does any
 * program that never asks (simple-shm draws nothing of its own). Each answer
 * is the decoration's configure, then the surface's (the protocol's order). */
#include <wayland-server.h>

#include "wl_server.h"
#include "xdg-decoration-unstable-v1-server-protocol.h"

#define DECORATION_MANAGER_VERSION 1

static void destroy_request(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wl_resource_destroy(r);
}

/* The mode taken and told: the window changes only when the mode does. */
static void take_mode(struct wl_resource *r, struct wls_surface *s, uint32_t mode) {
    bool undecorated = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
    zxdg_toplevel_decoration_v1_send_configure(r, mode);
    if (s->undecorated != undecorated) {
        s->undecorated = undecorated;
        wls_surface_decoration_changed(s);
    }
    wls_shell_reconfigure(s);
}

static void set_mode(struct wl_client *c, struct wl_resource *r, uint32_t mode) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c;
    if (mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE &&
        mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE) {
        wl_resource_post_error(r, ZXDG_TOPLEVEL_DECORATION_V1_ERROR_INVALID_MODE, "no such mode %u", mode);
        return;
    }
    if (s != NULL) {
        take_mode(r, s, mode);
    }
}

/* No preference: the server's, which is its tab. */
static void unset_mode(struct wl_client *c, struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    (void)c;
    if (s != NULL) {
        take_mode(r, s, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
}

static const struct zxdg_toplevel_decoration_v1_interface decoration_impl = {
    .destroy = destroy_request, .set_mode = set_mode, .unset_mode = unset_mode,
};

/* The decoration object gone: the surface keeps the mode it had. */
static void decoration_gone(struct wl_resource *r) {
    struct wls_surface *s = wl_resource_get_user_data(r);
    if (s != NULL) {
        s->decoration = NULL;
    }
}

/* Refusals of get_toplevel_decoration, as the protocol names them; 0: none. */
static uint32_t refusal_of(const struct wls_surface *s, const char **why) {
    if (s == NULL) {
        *why = "the toplevel is gone";
        return ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ORPHANED;
    }
    if (s->decoration != NULL) {
        *why = "the toplevel has a decoration already";
        return ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ALREADY_CONSTRUCTED;
    }
    if (s->scene_id != 0) {
        *why = "the toplevel has a buffer already";
        return ZXDG_TOPLEVEL_DECORATION_V1_ERROR_UNCONFIGURED_BUFFER;
    }
    return 0;
}

static void get_toplevel_decoration(struct wl_client *c, struct wl_resource *r, uint32_t id,
                                    struct wl_resource *toplevel) {
    struct wls_surface *s = wl_resource_get_user_data(toplevel);
    const char *why = NULL;
    uint32_t refused = refusal_of(s, &why);
    struct wl_resource *d;
    if (refused != 0 || why != NULL) {
        wl_resource_post_error(r, refused, "%s", why);
        return;
    }
    d = wl_resource_create(c, &zxdg_toplevel_decoration_v1_interface, wl_resource_get_version(r), id);
    if (d == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(d, &decoration_impl, s, decoration_gone);
    s->decoration = d;
}

static const struct zxdg_decoration_manager_v1_interface manager_impl = {
    .destroy = destroy_request, .get_toplevel_decoration = get_toplevel_decoration,
};

static void bind_manager(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *r = wl_resource_create(c, &zxdg_decoration_manager_v1_interface, (int)version, id);
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(r, &manager_impl, data, NULL);
}

int wls_decoration_init(struct wls *w) {
    return wl_global_create(w->display, &zxdg_decoration_manager_v1_interface, DECORATION_MANAGER_VERSION, w,
                            bind_manager) != NULL
               ? 0
               : -1;
}
