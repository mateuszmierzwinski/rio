/* xdg-decoration in displayd (plan E4.3; Matt's decision of 2026-12-22), end
 * to end on the host: client threads through RIO's libwayland, each on its
 * own transport pair.
 *
 * - One that draws its own title bar (client_side, as RIO's GTK patch makes
 *   GTK's header-bar windows say): told client_side, its window bare, its
 *   pixels from the window's top row, no close or zoom box of the server's,
 *   and its move request (sent on a press, as GTK's header bar does) starts
 *   the server's drag.
 * - One that never asks keeps the tab.
 * - Asking twice and an unknown mode are refused as the protocol names it. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "check.h"
#include "chrome.h"
#include "rio-transport.h"
#include "wl_server.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#define W 1280
#define H 720
#define WIN_W 120
#define WIN_H 80
#define TOP_ROWS 10
#define TOP_COLOUR 0xffcc2222u /* the program's own title bar */
#define BODY_COLOUR 0xff2244ccu

enum scenario { OWN_TITLE, NEVER_ASKS, TWICE, BAD_MODE, BAD_GEOMETRY };
#define MARGIN 10 /* the client's transparent shadow margin, outside its window geometry */

/* One client: what it does, and what it was told. */
struct run {
    enum scenario what;
    int fd;
    atomic_bool drawn, stop, configured, done;
    atomic_uint mode_told;
    atomic_uint error_code;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct xdg_wm_base *wm_base;
    struct wl_seat *seat;
    struct zxdg_decoration_manager_v1 *decorations;
    struct xdg_toplevel *top;
    /* The rest of what the client made, each destroyed before it disconnects
     * (libwayland frees no proxy of its own accord). */
    struct wl_registry *registry;
    struct wl_pointer *pointer;
    struct wl_surface *surface;
    struct xdg_surface *xdg_surface;
    struct wl_buffer *buffer;
    struct zxdg_toplevel_decoration_v1 *decoration[2];
};

static struct wls server;
static struct scene scene;
static uint32_t moved_window;
static atomic_bool move_seen;

/* ── the clients ───────────────────────────────────────────────────────── */

static void on_global(void *d, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t v) {
    struct run *r = d;
    (void)v;
    if (strcmp(iface, "wl_compositor") == 0) r->compositor = wl_registry_bind(reg, name, &wl_compositor_interface, 4);
    if (strcmp(iface, "wl_shm") == 0) r->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    if (strcmp(iface, "xdg_wm_base") == 0) r->wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
    if (strcmp(iface, "wl_seat") == 0) r->seat = wl_registry_bind(reg, name, &wl_seat_interface, 5);
    if (strcmp(iface, "zxdg_decoration_manager_v1") == 0)
        r->decorations = wl_registry_bind(reg, name, &zxdg_decoration_manager_v1_interface, 1);
}
static void on_global_remove(void *d, struct wl_registry *r, uint32_t n) { (void)d, (void)r, (void)n; }
static const struct wl_registry_listener registry_l = {on_global, on_global_remove};

static void on_surface_configure(void *d, struct xdg_surface *x, uint32_t serial) {
    xdg_surface_ack_configure(x, serial);
    ((struct run *)d)->configured = true;
}
static const struct xdg_surface_listener xdg_surface_l = {on_surface_configure};

static void on_mode(void *d, struct zxdg_toplevel_decoration_v1 *dec, uint32_t mode) {
    (void)dec;
    ((struct run *)d)->mode_told = mode;
}
static const struct zxdg_toplevel_decoration_v1_listener decoration_l = {on_mode};

/* A press on the window: as GTK's header bar does, the program asks to move. */
static void p_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t b, uint32_t state) {
    struct run *r = d;
    (void)p, (void)t, (void)b;
    if (state == WL_POINTER_BUTTON_STATE_PRESSED && r->top != NULL) {
        xdg_toplevel_move(r->top, r->seat, serial);
    }
}
static void p_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)p, (void)s, (void)sf, (void)x, (void)y;
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf) { (void)d, (void)p, (void)s, (void)sf; }
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)p, (void)t, (void)x, (void)y;
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d, (void)p, (void)t, (void)a, (void)v; }
static void p_frame(void *d, struct wl_pointer *p) { (void)d, (void)p; }
static const struct wl_pointer_listener pointer_l = {.enter = p_enter, .leave = p_leave, .motion = p_motion,
                                                     .button = p_button, .axis = p_axis, .frame = p_frame};

/* A buffer whose top rows are the program's own title bar. */
static struct wl_buffer *make_buffer(struct wl_shm *shm) {
    int fd = memfd_create("buf", MFD_CLOEXEC);
    uint32_t *px;
    struct wl_shm_pool *pool;
    struct wl_buffer *b;
    if (ftruncate(fd, WIN_W * WIN_H * 4) != 0) return NULL;
    px = mmap(NULL, WIN_W * WIN_H * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    for (int i = 0; i < WIN_W * WIN_H; i++) px[i] = i < WIN_W * TOP_ROWS ? TOP_COLOUR : BODY_COLOUR;
    munmap(px, WIN_W * WIN_H * 4);
    pool = wl_shm_create_pool(shm, fd, WIN_W * WIN_H * 4);
    b = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    return b;
}

/* The decoration asked for as the scenario says; the refused ones end here. */
static void ask_for_decoration(struct wl_display *dpy, struct run *r) {
    struct zxdg_toplevel_decoration_v1 *dec;
    if (r->what == NEVER_ASKS || r->what == BAD_GEOMETRY) {
        return;
    }
    dec = r->decoration[0] = zxdg_decoration_manager_v1_get_toplevel_decoration(r->decorations, r->top);
    zxdg_toplevel_decoration_v1_add_listener(dec, &decoration_l, r);
    if (r->what == TWICE) {
        r->decoration[1] = zxdg_decoration_manager_v1_get_toplevel_decoration(r->decorations, r->top);
    }
    zxdg_toplevel_decoration_v1_set_mode(dec, r->what == BAD_MODE ? 7u : ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
    if (wl_display_roundtrip(dpy) < 0) {
        r->error_code = wl_display_get_protocol_error(dpy, NULL, NULL) + 1u; /* 0 stays "none" */
    }
}

/* Every object the client made, destroyed: decorations before their
 * toplevel, as the protocol asks. */
static void let_go(struct run *r) {
    for (int i = 0; i < 2; i++) {
        if (r->decoration[i] != NULL) zxdg_toplevel_decoration_v1_destroy(r->decoration[i]);
    }
    if (r->buffer != NULL) wl_buffer_destroy(r->buffer);
    xdg_toplevel_destroy(r->top);
    xdg_surface_destroy(r->xdg_surface);
    wl_surface_destroy(r->surface);
    wl_pointer_destroy(r->pointer);
    zxdg_decoration_manager_v1_destroy(r->decorations);
    wl_seat_destroy(r->seat);
    xdg_wm_base_destroy(r->wm_base);
    wl_shm_destroy(r->shm);
    wl_compositor_destroy(r->compositor);
    wl_registry_destroy(r->registry);
}

/* The window drawn (unless the decoration was refused), its window geometry
 * inside a shadow margin as GTK's is; BAD_GEOMETRY gives a size of zero. */
static void draw(struct wl_display *dpy, struct run *r) {
    if (r->what == BAD_GEOMETRY) {
        xdg_surface_set_window_geometry(r->xdg_surface, 0, 0, 0, WIN_H);
        if (wl_display_roundtrip(dpy) < 0) {
            r->error_code = wl_display_get_protocol_error(dpy, NULL, NULL) + 1u;
        }
        return;
    }
    xdg_surface_set_window_geometry(r->xdg_surface, MARGIN, MARGIN, WIN_W - 2 * MARGIN, WIN_H - 2 * MARGIN);
    wl_surface_commit(r->surface);
    while (!r->configured && wl_display_dispatch(dpy) >= 0) {}
    r->buffer = make_buffer(r->shm);
    wl_surface_attach(r->surface, r->buffer, 0, 0);
    wl_surface_commit(r->surface);
    wl_display_roundtrip(dpy);
}

/* Runs to the drawn window, then serves events until told to stop. */
static void *client(void *arg) {
    struct run *r = arg;
    struct wl_display *dpy = wl_display_connect_to_fd(r->fd);
    r->registry = wl_display_get_registry(dpy);
    wl_registry_add_listener(r->registry, &registry_l, r);
    wl_display_roundtrip(dpy);
    r->pointer = wl_seat_get_pointer(r->seat);
    wl_pointer_add_listener(r->pointer, &pointer_l, r);
    r->surface = wl_compositor_create_surface(r->compositor);
    r->xdg_surface = xdg_wm_base_get_xdg_surface(r->wm_base, r->surface);
    xdg_surface_add_listener(r->xdg_surface, &xdg_surface_l, r);
    r->top = xdg_surface_get_toplevel(r->xdg_surface);
    ask_for_decoration(dpy, r);
    if (r->error_code == 0u) {
        draw(dpy, r);
    }
    r->drawn = true;
    while (!r->stop && r->error_code == 0u && wl_display_roundtrip(dpy) >= 0) {
        nanosleep(&(struct timespec){0, 1000000L}, NULL); /* events come with the roundtrips */
    }
    let_go(r);
    wl_display_disconnect(dpy);
    r->done = true;
    return NULL;
}

/* ── the server's side ──────────────────────────────────────────────────── */

static bool record_move(void *ctx, uint32_t window) {
    (void)ctx;
    moved_window = window;
    move_seen = true;
    return true;
}

static void serve_until(atomic_bool *flag) {
    struct timespec t = {0, 1000000L};
    for (int i = 0; i < 3000 && !*flag; i++) {
        wls_poll(&server);
        nanosleep(&t, NULL);
    }
    for (int i = 0; i < 50; i++) {
        wls_poll(&server);
        nanosleep(&t, NULL);
    }
}

static void start(struct run *r, pthread_t *thread, enum scenario what) {
    int pair[2];
    r->what = what;
    CHECK(rio_transport_pair(pair) == 0 && wls_add_client(&server, pair[0]) == 0);
    r->fd = pair[1];
    pthread_create(thread, NULL, client, r);
    serve_until(&r->drawn);
}

/* The client told to stop, served until it has, and joined. */
static void finish(struct run *r, pthread_t thread) {
    r->stop = true;
    serve_until(&r->done);
    pthread_join(thread, NULL);
}

/* The window opened last: the one on top. */
static const struct window *newest_window(void) {
    return scene.windows != 0 ? &scene.window[scene.order[scene.windows - 1u]] : NULL;
}

static void test_a_window_that_draws_its_own_title_bar(void) {
    static struct run r;
    pthread_t thread;
    const struct window *win;
    start(&r, &thread, OWN_TITLE);
    win = newest_window();
    CHECK(r.mode_told == ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE && win != NULL);
    if (win == NULL) return;
    CHECK(win->bare && win->tab.height == 0 && win->at.w == WIN_W && win->at.h == WIN_H);
    CHECK(win->surface.px[5 * WIN_W + 5] == TOP_COLOUR); /* its own title bar at the window's top */
    CHECK(!wls_close_pressed(&server, win->id, win->at.x + 20, win->at.y + 5));
    CHECK(!wls_zoom_pressed(&server, win->id, win->at.x + WIN_W - 10, win->at.y + 5));
    CHECK(!scene_window_contains(win, win->at.x + 3, win->at.y + 3)); /* the margin lets the pointer through */
    CHECK(scene_window_contains(win, win->at.x + MARGIN, win->at.y + MARGIN));
    CHECK(!scene_window_contains(win, win->at.x + WIN_W - MARGIN, win->at.y + 20));
    wls_pointer(&server, win->id, win->at.x + 30, win->at.y + MARGIN + 3, 1u);
    serve_until(&move_seen);
    CHECK(moved_window == win->id);
    finish(&r, thread);
}

static void test_a_window_that_never_asks_keeps_its_tab(void) {
    static struct run r;
    pthread_t thread;
    const struct window *win;
    start(&r, &thread, NEVER_ASKS);
    win = newest_window();
    CHECK(win != NULL && !win->bare && win->tab.height > 0 && win->at.h == WIN_H + CHROME_TITLE_HEIGHT);
    finish(&r, thread);
}

static void test_refusals(void) {
    static struct run twice, bad, empty;
    pthread_t a, b, c;
    start(&twice, &a, TWICE);
    finish(&twice, a);
    CHECK(twice.error_code == ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ALREADY_CONSTRUCTED + 1u);
    start(&bad, &b, BAD_MODE);
    finish(&bad, b);
    CHECK(bad.error_code == ZXDG_TOPLEVEL_DECORATION_V1_ERROR_INVALID_MODE + 1u);
    start(&empty, &c, BAD_GEOMETRY);
    finish(&empty, c);
    CHECK(empty.error_code == XDG_SURFACE_ERROR_INVALID_SIZE + 1u);
}

int main(int argc, char **argv) {
    struct canvas back = {calloc(W * H, 4), W, H, W}, wallpaper = {calloc(W * H, 4), W, H, W};
    (void)argc;
    scene_init(&scene, back, &wallpaper);
    CHECK(wls_init(&server, &scene, NULL, argv[1] != NULL ? argv[1] : "userland/ui/displayd/data/us.xkb") == 0);
    server.begin_move = record_move;
    RUN(test_a_window_that_draws_its_own_title_bar);
    RUN(test_a_window_that_never_asks_keeps_its_tab);
    RUN(test_refusals);
    wls_destroy(&server);
    free(back.px), free(wallpaper.px);
    return check_failures != 0;
}
