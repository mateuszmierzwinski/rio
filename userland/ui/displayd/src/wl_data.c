/* wl_data — wl_data_device_manager (plan E4.9): what GTK 3 waits for before
 * it makes its seat (gdkdisplay-wayland.c postpones every seat until the
 * compositor and a data device manager are both there).
 *
 * The selection (copy and paste) is whole: a client's selection is held, the
 * source it replaces is told it was cancelled, and the client with keyboard
 * focus is offered it (a wl_data_offer naming its types) on focus and
 * whenever it changes; reading an offer hands the descriptor to the source,
 * which writes into it. An offer of a selection since replaced delivers
 * nothing. A source names at most SOURCE_MIMES_MAX types, each at most
 * MIME_MAX bytes: what a client can make the server keep is bounded.
 * **Not yet:** drag and drop, which is cancelled at once. */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-server.h>

#include "wl_server.h"

#define DATA_MANAGER_VERSION 3
#define SOURCE_MIMES_MAX 32u
#define MIME_MAX 255u

/* A data source's types, as it offered them. */
struct source_types {
    char *mime[SOURCE_MIMES_MAX];
    uint32_t n;
};

/* An offer made to a client: of the selection whose serial it was. */
struct offer {
    struct wls *server;
    uint32_t serial;
};

static void destroy_request(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wl_resource_destroy(r);
}

/* ── wl_data_source ────────────────────────────────────────────────────── */

static void source_offer(struct wl_client *c, struct wl_resource *r, const char *mime) {
    struct source_types *t = wl_resource_get_user_data(r);
    (void)c;
    if (t != NULL && t->n < SOURCE_MIMES_MAX && strlen(mime) <= MIME_MAX) {
        t->mime[t->n] = strdup(mime);
        t->n += t->mime[t->n] != NULL ? 1u : 0u;
    }
}

static void source_gone(struct wl_resource *r) {
    struct source_types *t = wl_resource_get_user_data(r);
    for (uint32_t i = 0; t != NULL && i < t->n; i++) {
        free(t->mime[i]);
    }
    free(t);
}

static void source_set_actions(struct wl_client *c, struct wl_resource *r, uint32_t actions) {
    (void)c, (void)r, (void)actions; /* drag and drop's: none is carried */
}

static const struct wl_data_source_interface source_impl = {
    .offer = source_offer, .destroy = destroy_request, .set_actions = source_set_actions,
};

/* ── offers ──────────────────────────────────────────────────────────── */

static void offer_accept(struct wl_client *c, struct wl_resource *r, uint32_t serial, const char *mime) {
    (void)c, (void)r, (void)serial, (void)mime; /* drag and drop's */
}

/* The client wants the selection as `mime`, written into fd: the source
 * writes it, if this offer is still of the selection there is. */
static void offer_receive(struct wl_client *c, struct wl_resource *r, const char *mime, int32_t fd) {
    const struct offer *o = wl_resource_get_user_data(r);
    (void)c;
    if (o != NULL && o->server->selection != NULL && o->serial == o->server->selection_serial) {
        wl_data_source_send_send(o->server->selection, mime, fd);
    }
    close(fd); /* the source has its own copy now, or nobody needs it */
}

static void offer_finish(struct wl_client *c, struct wl_resource *r) {
    (void)c, (void)r; /* drag and drop's */
}

static void offer_set_actions(struct wl_client *c, struct wl_resource *r, uint32_t actions, uint32_t preferred) {
    (void)c, (void)r, (void)actions, (void)preferred; /* drag and drop's */
}

static const struct wl_data_offer_interface offer_impl = {
    .accept = offer_accept, .receive = offer_receive, .destroy = destroy_request, .finish = offer_finish,
    .set_actions = offer_set_actions,
};

static void offer_gone(struct wl_resource *r) {
    free(wl_resource_get_user_data(r));
}

/* The selection offered through data device d: an offer naming its types,
 * then the selection event; or no selection. */
static void offer_selection(struct wls *w, struct wl_resource *d) {
    const struct source_types *t = w->selection != NULL ? wl_resource_get_user_data(w->selection) : NULL;
    struct offer *o = t != NULL ? malloc(sizeof *o) : NULL;
    struct wl_resource *r =
        o != NULL ? wl_resource_create(wl_resource_get_client(d), &wl_data_offer_interface, wl_resource_get_version(d), 0)
                  : NULL;
    if (r == NULL) {
        free(o);
        wl_data_device_send_selection(d, NULL);
        return;
    }
    *o = (struct offer){w, w->selection_serial};
    wl_resource_set_implementation(r, &offer_impl, o, offer_gone);
    wl_data_device_send_data_offer(d, r);
    for (uint32_t i = 0; i < t->n; i++) {
        wl_data_offer_send_offer(r, t->mime[i]);
    }
    wl_data_device_send_selection(d, r);
}

void wls_data_offer_to(struct wls *w, struct wl_client *client) {
    struct wl_resource *d;
    wl_resource_for_each(d, &w->data_devices) {
        if (wl_resource_get_client(d) == client) {
            offer_selection(w, d);
        }
    }
}

/* The client with keyboard focus, offered the selection anew. */
static void offer_to_focus(struct wls *w) {
    if (w->keyboard_focus != NULL) {
        wls_data_offer_to(w, wl_resource_get_client(w->keyboard_focus->resource));
    }
}

/* ── the selection ─────────────────────────────────────────────────────── */

/* The source holding the selection went: nothing holds it now, and the
 * focused client is told so. */
static void selection_gone(struct wl_listener *l, void *data) {
    struct wls *w = wl_container_of(l, w, selection_gone);
    (void)data;
    w->selection = NULL;
    w->selection_serial++;
    wl_list_remove(&w->selection_gone.link);
    offer_to_focus(w);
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
    w->selection_serial++;
    if (source != NULL) {
        w->selection_gone.notify = selection_gone;
        wl_resource_add_destroy_listener(source, &w->selection_gone);
    }
    offer_to_focus(w);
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
    struct source_types *t = calloc(1, sizeof *t);
    struct wl_resource *s = t != NULL ? wl_resource_create(c, &wl_data_source_interface, wl_resource_get_version(r), id)
                                      : NULL;
    if (s == NULL) {
        free(t);
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(s, &source_impl, t, source_gone);
}

static void device_gone(struct wl_resource *r) {
    wl_list_remove(wl_resource_get_link(r));
}

static void get_data_device(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat) {
    struct wl_resource *d = wl_resource_create(c, &wl_data_device_interface, wl_resource_get_version(r), id);
    (void)seat; /* there is one seat */
    if (d == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(d, &device_impl, wl_resource_get_user_data(r), device_gone);
    wl_list_insert(&((struct wls *)wl_resource_get_user_data(r))->data_devices, wl_resource_get_link(d));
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
    w->selection_serial = 0;
    wl_list_init(&w->data_devices);
    return wl_global_create(w->display, &wl_data_device_manager_interface, DATA_MANAGER_VERSION, w, bind_manager) !=
                   NULL
               ? 0
               : -1;
}
