/* wl_server — the server's frame of things (see wl_server.h): the display,
 * clients, polling, and the surfaces' frame callbacks. */
#include "wl_server.h"

#include "launch.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server.h>

#include "rio-transport.h"
#include "rio-wayland-server.h"

#define KEYMAP_MAX (1u << 20)
#define ACCEPTS_A_WAKE 16 /* clients taken a wake at most: a flood of hellos cannot starve the frame */

uint32_t wls_now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u);
}

/* The keymap file, read whole; false when there is none (no keyboard then). */
static bool read_keymap(struct wls *w, const char *path) {
    FILE *f = path != NULL ? fopen(path, "rb") : NULL;
    size_t n;
    if (f == NULL) {
        return false;
    }
    w->keymap = malloc(KEYMAP_MAX + 1u);
    n = w->keymap != NULL ? fread(w->keymap, 1, KEYMAP_MAX, f) : 0u;
    fclose(f);
    if (n == 0 || n == KEYMAP_MAX) {
        free(w->keymap);
        w->keymap = NULL;
        return false;
    }
    w->keymap[n] = '\0';
    w->keymap_size = n + 1u; /* the NUL counted, as clients map it */
    return true;
}

int wls_init(struct wls *w, struct scene *scene, const struct canvas_font *font, const char *keymap_path) {
    *w = (struct wls){.scene = scene, .font = font, .listener = -1};
    wl_list_init(&w->surfaces);
    wl_list_init(&w->pointers);
    wl_list_init(&w->keyboards);
    w->display = wl_display_create();
    if (w->display == NULL) {
        return -1;
    }
    (void)read_keymap(w, keymap_path);
    if (wl_display_init_shm(w->display) != 0 || wls_compositor_init(w) != 0 || wls_shell_init(w) != 0 ||
        wls_seat_init(w) != 0 || wls_data_init(w) != 0 || wls_decoration_init(w) != 0) {
        return -1;
    }
    return 0;
}

/* Each waiting hello on the listener made a client (the event loop's call):
 * one thrown away for being malformed, or refused, does not stop the rest. */
static int accept_clients(int fd, uint32_t mask, void *data) {
    struct wls *w = data;
    int fds[2];
    (void)mask;
    for (int i = 0; i < ACCEPTS_A_WAKE; i++) {
        if (rio_transport_accept(fd, fds) != 0) {
            if (errno == EAGAIN) {
                break;
            }
            continue;
        }
        if (wl_client_create_rio(w->display, fds[0], fds[1]) == NULL) {
            close(fds[0]);
            close(fds[1]);
        }
    }
    return 0;
}

int wls_listen(struct wls *w, const char *port) {
    w->listener = rio_transport_listen(port);
    if (w->listener < 0) {
        return -1;
    }
    w->listening = wl_event_loop_add_fd(wl_display_get_event_loop(w->display), w->listener, WL_EVENT_READABLE,
                                        accept_clients, w);
    if (w->listening == NULL) {
        close(w->listener);
        w->listener = -1;
        return -1;
    }
    return 0;
}

void wls_destroy(struct wls *w) {
    if (w->listening != NULL) {
        wl_event_source_remove(w->listening);
        close(w->listener);
    }
    if (w->display != NULL) {
        wl_display_destroy_clients(w->display);
        wl_display_destroy(w->display);
    }
    free(w->keymap);
    *w = (struct wls){0};
}

int wls_add_client(struct wls *w, int fd) {
    return wl_client_create(w->display, fd) != NULL ? 0 : -1;
}

/* A surface's frame callbacks from its last commit: done, and let go. */
static void answer_frames(struct wls_surface *s, uint32_t now) {
    struct wl_resource *cb, *next;
    wl_resource_for_each_safe (cb, next, &s->frames) {
        wl_callback_send_done(cb, now);
        wl_resource_destroy(cb);
    }
}

void wls_poll(struct wls *w) {
    struct wls_surface *s;
    struct wl_resource *r;
    uint32_t now = wls_now_ms();
    wl_resource_for_each (r, &w->surfaces) {
        s = wl_resource_get_user_data(r);
        answer_frames(s, now);
    }
    wl_event_loop_dispatch(wl_display_get_event_loop(w->display), 0);
    wl_display_flush_clients(w->display);
}

struct wls_surface *wls_surface_of_window(const struct wls *w, uint32_t id) {
    struct wl_resource *r;
    wl_resource_for_each (r, &w->surfaces) {
        struct wls_surface *s = wl_resource_get_user_data(r);
        if (id != 0 && s->scene_id == id) {
            return s;
        }
    }
    return NULL;
}

void wls_tasks(const struct wls *w, struct panel_state *st, uint32_t top) {
    struct wl_resource *r;
    wl_resource_for_each(r, &w->surfaces) {
        const struct wls_surface *s = wl_resource_get_user_data(r);
        if (s != NULL && s->scene_id != 0) {
            panel_add_task(st, s->scene_id, launch_icon_for(s->title), s->title[0] != '\0' ? s->title : "Wayland", "Wayland",
                           PANEL_MARK_DOT, top);
        }
    }
}

uint32_t wls_pid(const struct wls *w, uint32_t id) {
    const struct wls_surface *s = wls_surface_of_window(w, id);
    pid_t pid = 0;
    if (s != NULL) {
        wl_client_get_credentials(wl_resource_get_client(s->resource), &pid, NULL, NULL);
    }
    return pid > 0 ? (uint32_t)pid : 0;
}

bool wls_owner(const struct wls *w, uint32_t id) {
    return wls_surface_of_window(w, id) != NULL;
}
