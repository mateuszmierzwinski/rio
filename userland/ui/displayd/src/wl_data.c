/* wl_data — wl_data_device_manager (plan E4.9): what GTK 3 waits for before
 * it makes its seat (gdkdisplay-wayland.c postpones every seat until the
 * compositor and a data device manager are both there).
 *
 * As far as it goes, it is real: data sources and data devices are made and
 * let go; a client's selection is held, and the source it replaces is told
 * it was cancelled, as the protocol says. **Not yet:** offering a selection
 * to other clients (no wl_data_offer is ever sent, so pasting between
 * programs finds nothing), and drag and drop, which is cancelled at once. */
#include <wayland-server.h>

#include "wl_server.h"

#define DATA_MANAGER_VERSION 3

static void destroy_request(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wl_resource_destroy(r);
}

/* ── wl_data_source ────────────────────────────────────────────────────── */

static void source_offer(struct wl_client *c, struct wl_resource *r, const char *mime) {
    (void)c, (void)r, (void)mime; /* kept by the client; no other client asks yet */
}

static void source_set_actions(struct wl_client *c, struct wl_resource *r, uint32_t actions) {
    (void)c, (void)r, (void)actions; /* drag and drop's: none is carried */
}

static const struct wl_data_source_interface source_impl = {
    .offer = source_offer, .destroy = destroy_request, .set_actions = source_set_actions,
};

/* ── the selection ─────────────────────────────────────────────────────── */

/* The source holding the selection went: nothing holds it now. */
static void selection_gone(struct wl_listener *l, void *data) {
    struct wls *w = wl_container_of(l, w, selection_gone);
    (void)data;
    w->selection = NULL;
    wl_list_remove(&w->selection_gone.link);
}

/* The selection given to `source` (NULL: cleared); the source it had before
 * is told it was cancelled. */
static void take_selection(struct wls *w, struct wl_resource *source) {
    struct wl_resource *old = w->selection;
    if (old == source) {
        return;
    }
    if (old != NULL) {
        wl_list_remove(&w->selection_gone.link);
        wl_data_source_send_cancelled(old);
    }
    w->selection = source;
    if (source != NULL) {
        w->selection_gone.notify = selection_gone;
        wl_resource_add_destroy_listener(source, &w->selection_gone);
    }
}

/* ── wl_data_device ────────────────────────────────────────────────────── */

static void start_drag(struct wl_client *c, struct wl_resource *r, struct wl_resource *source,
                       struct wl_resource *origin, struct wl_resource *icon, uint32_t serial) {
    (void)c, (void)r, (void)origin, (void)icon, (void)serial;
    if (source != NULL) {
        wl_data_source_send_cancelled(source); /* no drag and drop yet: refused at once */
    }
}

static void set_selection(struct wl_client *c, struct wl_resource *r, struct wl_resource *source, uint32_t serial) {
    (void)c, (void)serial;
    take_selection(wl_resource_get_user_data(r), source);
}

static const struct wl_data_device_interface device_impl = {
    .start_drag = start_drag, .set_selection = set_selection, .release = destroy_request,
};

/* ── wl_data_device_manager ────────────────────────────────────────────── */

static void create_data_source(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *s = wl_resource_create(c, &wl_data_source_interface, wl_resource_get_version(r), id);
    if (s == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(s, &source_impl, NULL, NULL);
}

static void get_data_device(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat) {
    struct wl_resource *d = wl_resource_create(c, &wl_data_device_interface, wl_resource_get_version(r), id);
    (void)seat; /* there is one seat */
    if (d == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(d, &device_impl, wl_resource_get_user_data(r), NULL);
}

static const struct wl_data_device_manager_interface manager_impl = {
    .create_data_source = create_data_source, .get_data_device = get_data_device,
};

static void bind_manager(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *r = wl_resource_create(c, &wl_data_device_manager_interface, (int)version, id);
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(r, &manager_impl, data, NULL);
}

int wls_data_init(struct wls *w) {
    w->selection = NULL;
    return wl_global_create(w->display, &wl_data_device_manager_interface, DATA_MANAGER_VERSION, w, bind_manager) !=
                   NULL
               ? 0
               : -1;
}
