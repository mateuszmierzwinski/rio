/* displayd's Wayland side (plan E4.8), end to end on the host: a client thread
 * speaking through upstream's own client library (RIO's port, its transport a
 * socket pair here) maps a toplevel and draws into it; the test checks the
 * window's pixels in the scene, then drives the pointer, keys and the close
 * button through displayd's entry points and checks what the client was told,
 * and that the keymap it got is the one served. */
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
#include "xdg-shell-client-protocol.h"

#define W 1280
#define H 720
#define WIN_W 200
#define WIN_H 100

static struct wls server;
static struct scene scene;
static struct canvas back, wallpaper;
static int client_fd;
static atomic_bool stop, drawn, configured, closed, keymap_ok;
static atomic_int sources_cancelled, last_w, last_h;
static atomic_bool last_maximized, offered_text;
static atomic_int paste_fd = -1, selections_seen;
static struct wl_data_offer *current_offer; /* the client's to destroy, as the selection moves on */
static atomic_int entered, motions, presses, keys_down, last_key, enter_x, enter_y, frames_done;

/* ── the client ─────────────────────────────────────────────────────────── */

static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *wm_base;
static struct wl_seat *seat;
static struct wl_data_device_manager *data_manager;

static void on_global(void *d, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t v) {
    (void)d, (void)v;
    if (strcmp(iface, "wl_compositor") == 0) compositor = wl_registry_bind(reg, name, &wl_compositor_interface, 4);
    if (strcmp(iface, "wl_shm") == 0) shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    if (strcmp(iface, "xdg_wm_base") == 0) wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
    if (strcmp(iface, "wl_seat") == 0) seat = wl_registry_bind(reg, name, &wl_seat_interface, 5);
    if (strcmp(iface, "wl_data_device_manager") == 0)
        data_manager = wl_registry_bind(reg, name, &wl_data_device_manager_interface, 3);
}

static void on_global_remove(void *d, struct wl_registry *r, uint32_t n) { (void)d, (void)r, (void)n; }
static const struct wl_registry_listener registry_l = {on_global, on_global_remove};

static void on_surface_configure(void *d, struct xdg_surface *x, uint32_t serial) {
    (void)d;
    xdg_surface_ack_configure(x, serial);
    configured = true;
}
static const struct xdg_surface_listener xdg_surface_l = {on_surface_configure};

static void on_top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s) {
    const uint32_t *state;
    bool maximized = false;
    (void)d, (void)t;
    wl_array_for_each(state, s) {
        maximized = maximized || *state == XDG_TOPLEVEL_STATE_MAXIMIZED;
    }
    last_w = w, last_h = h, last_maximized = maximized;
}
static void on_top_close(void *d, struct xdg_toplevel *t) { (void)d, (void)t, closed = true; }
static const struct xdg_toplevel_listener top_l = {.configure = on_top_configure, .close = on_top_close};

static void p_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)p, (void)s, (void)sf;
    entered++, enter_x = wl_fixed_to_int(x), enter_y = wl_fixed_to_int(y);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *sf) { (void)d, (void)p, (void)s, (void)sf; }
static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)p, (void)t, (void)x, (void)y, motions++;
}
static void p_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st) {
    (void)d, (void)p, (void)s, (void)t;
    presses += b == 0x110 && st == WL_POINTER_BUTTON_STATE_PRESSED;
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) { (void)d, (void)p, (void)t, (void)a, (void)v; }
static void p_frame(void *d, struct wl_pointer *p) { (void)d, (void)p; }
static const struct wl_pointer_listener pointer_l = {.enter = p_enter, .leave = p_leave, .motion = p_motion,
                                                     .button = p_button, .axis = p_axis, .frame = p_frame};

static void k_keymap(void *d, struct wl_keyboard *k, uint32_t fmt, int32_t fd, uint32_t size) {
    char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    (void)d, (void)k;
    keymap_ok = fmt == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && map != MAP_FAILED && strncmp(map, "xkb_keymap", 10) == 0 &&
                map[size - 1] == '\0';
    if (map != MAP_FAILED) munmap(map, size);
    close(fd);
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf, struct wl_array *keys) {
    (void)d, (void)k, (void)s, (void)sf, (void)keys;
}
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *sf) { (void)d, (void)k, (void)s, (void)sf; }
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st) {
    (void)d, (void)k, (void)s, (void)t;
    keys_down += st == WL_KEYBOARD_KEY_STATE_PRESSED, last_key = (int)key;
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t g) {
    (void)d, (void)k, (void)s, (void)a, (void)b, (void)c, (void)g;
}
static void k_repeat(void *d, struct wl_keyboard *k, int32_t r, int32_t dl) { (void)d, (void)k, (void)r, (void)dl; }
static const struct wl_keyboard_listener keyboard_l = {k_keymap, k_enter, k_leave, k_key, k_mods, k_repeat};

static void on_frame_done(void *d, struct wl_callback *cb, uint32_t t) {
    (void)d, (void)t;
    wl_callback_destroy(cb);
    frames_done++;
}
static const struct wl_callback_listener frame_l = {on_frame_done};

/* A 200x100 buffer, all of it 0xff336699, as a memfd pool. */
static struct wl_buffer *make_buffer(void) {
    int fd = memfd_create("buf", MFD_CLOEXEC);
    uint32_t *px;
    struct wl_shm_pool *pool;
    struct wl_buffer *b;
    if (ftruncate(fd, WIN_W * WIN_H * 4) != 0) return NULL;
    px = mmap(NULL, WIN_W * WIN_H * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    for (int i = 0; i < WIN_W * WIN_H; i++) px[i] = 0xff336699u;
    munmap(px, WIN_W * WIN_H * 4);
    pool = wl_shm_create_pool(shm, fd, WIN_W * WIN_H * 4);
    b = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    return b;
}

static void on_source_target(void *d, struct wl_data_source *s, const char *m) { (void)d, (void)s, (void)m; }
static void on_source_send(void *d, struct wl_data_source *s, const char *m, int32_t fd) {
    (void)d, (void)s, (void)m;
    (void)!write(fd, "paste", 5); /* what the selection holds, into the reader's pipe */
    close(fd);
}
static void on_source_cancelled(void *d, struct wl_data_source *s) {
    (void)d, (void)s;
    sources_cancelled++;
}
static const struct wl_data_source_listener source_l = {.target = on_source_target, .send = on_source_send,
                                                        .cancelled = on_source_cancelled};

static void on_offer_offer(void *d, struct wl_data_offer *o, const char *mime) {
    (void)d, (void)o;
    offered_text = offered_text || strcmp(mime, "text/plain;charset=utf-8") == 0;
}
static void on_offer_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d, (void)o, (void)a; }
static const struct wl_data_offer_listener offer_l = {.offer = on_offer_offer, .source_actions = on_offer_actions,
                                                      .action = on_offer_actions};

static void on_dev_offer(void *d, struct wl_data_device *dev, struct wl_data_offer *o) {
    (void)d, (void)dev;
    wl_data_offer_add_listener(o, &offer_l, NULL);
}
static void on_dev_enter(void *d, struct wl_data_device *dev, uint32_t s, struct wl_surface *sf, wl_fixed_t x,
                         wl_fixed_t y, struct wl_data_offer *o) {
    (void)d, (void)dev, (void)s, (void)sf, (void)x, (void)y, (void)o;
}
static void on_dev_leave(void *d, struct wl_data_device *dev) { (void)d, (void)dev; }
static void on_dev_motion(void *d, struct wl_data_device *dev, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)dev, (void)t, (void)x, (void)y;
}
static void on_dev_drop(void *d, struct wl_data_device *dev) { (void)d, (void)dev; }

/* The selection offered (as the window gained focus): read as text, through
 * a pipe the source writes into. */
static void on_dev_selection(void *d, struct wl_data_device *dev, struct wl_data_offer *o) {
    int pipefd[2];
    (void)d, (void)dev;
    selections_seen++;
    if (current_offer != NULL && current_offer != o) {
        wl_data_offer_destroy(current_offer);
    }
    current_offer = o;
    if (o == NULL || !offered_text || paste_fd >= 0 || pipe(pipefd) != 0) {
        return;
    }
    wl_data_offer_receive(o, "text/plain;charset=utf-8", pipefd[1]);
    close(pipefd[1]);
    paste_fd = pipefd[0];
}
static const struct wl_data_device_listener device_l = {.data_offer = on_dev_offer, .enter = on_dev_enter,
                                                        .leave = on_dev_leave, .motion = on_dev_motion,
                                                        .drop = on_dev_drop, .selection = on_dev_selection};

/* The data device (GTK 3 waits for it before making its seat): a selection
 * set and then replaced, which cancels the first source, and a drag, which
 * is cancelled at once. */
static void use_the_data_device(struct wl_display *dpy, struct wl_surface *origin, struct wl_data_source *src[3],
                                struct wl_data_device **dev) {
    *dev = wl_data_device_manager_get_data_device(data_manager, seat);
    wl_data_device_add_listener(*dev, &device_l, NULL);
    for (int i = 0; i < 3; i++) {
        src[i] = wl_data_device_manager_create_data_source(data_manager);
        wl_data_source_add_listener(src[i], &source_l, NULL);
        wl_data_source_offer(src[i], "text/plain;charset=utf-8");
    }
    wl_data_device_set_selection(*dev, src[0], 1);
    wl_data_device_set_selection(*dev, src[1], 2);
    wl_data_device_start_drag(*dev, src[2], origin, NULL, 3);
    wl_display_roundtrip(dpy);
}

/* Everything the client made, let go before it disconnects. */
struct client_objects {
    struct wl_registry *registry;
    struct wl_pointer *pointer;
    struct wl_keyboard *keyboard;
    struct wl_surface *surface;
    struct xdg_surface *xs;
    struct xdg_toplevel *top;
    struct wl_buffer *buffer;
    struct wl_data_source *source[3];
    struct wl_data_device *data_device;
};

static void let_go(struct client_objects *o) {
    for (int i = 0; i < 3; i++) {
        wl_data_source_destroy(o->source[i]);
    }
    if (current_offer != NULL) {
        wl_data_offer_destroy(current_offer);
    }
    wl_data_device_release(o->data_device);
    wl_data_device_manager_destroy(data_manager);
    wl_buffer_destroy(o->buffer);
    xdg_toplevel_destroy(o->top);
    xdg_surface_destroy(o->xs);
    wl_surface_destroy(o->surface);
    wl_pointer_destroy(o->pointer);
    wl_keyboard_destroy(o->keyboard);
    wl_seat_destroy(seat);
    xdg_wm_base_destroy(wm_base);
    wl_shm_destroy(shm);
    wl_compositor_destroy(compositor);
    wl_registry_destroy(o->registry);
}

static void *client(void *unused) {
    struct wl_display *dpy = wl_display_connect_to_fd(client_fd);
    struct client_objects o;
    struct wl_surface *surface;
    struct xdg_surface *xs;
    struct xdg_toplevel *top;
    (void)unused;
    o.registry = wl_display_get_registry(dpy);
    wl_registry_add_listener(o.registry, &registry_l, NULL);
    wl_display_roundtrip(dpy);
    o.pointer = wl_seat_get_pointer(seat), o.keyboard = wl_seat_get_keyboard(seat);
    wl_pointer_add_listener(o.pointer, &pointer_l, NULL);
    wl_keyboard_add_listener(o.keyboard, &keyboard_l, NULL);
    surface = wl_compositor_create_surface(compositor);
    xs = xdg_wm_base_get_xdg_surface(wm_base, surface);
    xdg_surface_add_listener(xs, &xdg_surface_l, NULL);
    top = xdg_surface_get_toplevel(xs);
    xdg_toplevel_add_listener(top, &top_l, NULL);
    xdg_toplevel_set_title(top, "wayland test");
    wl_surface_commit(surface);
    while (!configured && wl_display_dispatch(dpy) >= 0) {}
    o.surface = surface, o.xs = xs, o.top = top, o.buffer = make_buffer();
    wl_surface_attach(surface, o.buffer, 0, 0);
    wl_surface_damage_buffer(surface, 0, 0, WIN_W, WIN_H);
    wl_callback_add_listener(wl_surface_frame(surface), &frame_l, NULL);
    wl_surface_commit(surface);
    wl_display_roundtrip(dpy);
    use_the_data_device(dpy, surface, o.source, &o.data_device);
    drawn = true;
    while (!stop && wl_display_dispatch(dpy) >= 0) {}
    let_go(&o);
    wl_display_disconnect(dpy);
    return NULL;
}

/* ── the server's side ──────────────────────────────────────────────────── */

/* Polls the server every millisecond: `polls` times, or until *flag (NULL: none). */
static void serve(int polls, atomic_bool *flag) {
    struct timespec t = {0, 1000000L};
    for (int i = 0; i < polls && (flag == NULL || !*flag); i++) {
        wls_poll(&server);
        nanosleep(&t, NULL);
    }
}

static void serve_until(atomic_bool *flag) { serve(3000, flag); }

static void serve_a_while(void) { serve(50, NULL); }

static uint32_t the_window(void) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++)
        if (scene.window[i].id != 0 && wls_owner(&server, scene.window[i].id)) return scene.window[i].id;
    return 0;
}

static void test_a_window_is_drawn(void) {
    struct canvas_rect at;
    uint32_t id;
    serve_until(&drawn);
    serve_a_while();
    id = the_window();
    CHECK(drawn && id != 0 && scene_place(&scene, id, &at) == 0);
    CHECK(at.w == WIN_W && at.h == WIN_H + CHROME_TITLE_HEIGHT);
    CHECK(scene_surface(&scene, id)->px[(CHROME_TITLE_HEIGHT + 10) * WIN_W + 10] == 0xff336699u);
    CHECK(frames_done == 1 && keymap_ok);
    CHECK(sources_cancelled == 2 && server.selection != NULL); /* the replaced one and the drag's */
}

static const struct window *window_of(uint32_t id) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++)
        if (scene.window[i].id == id) return &scene.window[i];
    return NULL;
}

/* The zoom box (a Wayland toplevel's): pressed, the window is asked to fill
 * the free part of the screen, maximized, and moved to its corner; pressed
 * again, its own size and place come back. The close box is not it. */
static void test_the_zoom_box(void) {
    uint32_t id = the_window();
    const struct window *win = window_of(id);
    struct canvas_rect at, zoomed;
    int32_t zx, zy = CHROME_TITLE_HEIGHT / 2;
    scene_place(&scene, id, &at);
    zx = win->tab.width - CHROME_ZOOM_ROOM + 2 + 5;
    CHECK(!wls_zoom_pressed(&server, id, at.x + 15, at.y + zy));
    CHECK(wls_zoom_pressed(&server, id, at.x + zx, at.y + zy));
    serve_a_while();
    scene_place(&scene, id, &zoomed);
    CHECK(last_maximized && last_w == W && last_h == H - CHROME_TITLE_HEIGHT); /* the whole screen */
    CHECK(zoomed.x == 0 && zoomed.y == 0);
    CHECK(wls_zoomed(&server, id) && wls_zoom(&server, id, true) && !wls_zoom(&server, 9999, true));
    CHECK(wls_zoom_pressed(&server, id, zoomed.x + zx, zoomed.y + zy));
    serve_a_while();
    scene_place(&scene, id, &zoomed);
    CHECK(!last_maximized && last_w == WIN_W && last_h == WIN_H && zoomed.x == at.x && zoomed.y == at.y);
}

static void test_pointer_and_keys(void) {
    struct canvas_rect at;
    uint32_t id = the_window();
    scene_place(&scene, id, &at);
    wls_pointer(&server, id, at.x + 20, at.y + CHROME_TITLE_HEIGHT + 30, 0);
    wls_pointer(&server, id, at.x + 21, at.y + CHROME_TITLE_HEIGHT + 30, 1);
    wls_focus(&server, id);
    wls_key(&server, 'a', true);
    wls_key(&server, 'a', false);
    wls_pointer(&server, id, at.x + 21, at.y + 5, 0); /* the title bar: the server's, not the client's */
    serve_a_while();
    CHECK(entered == 1 && enter_x == 20 && enter_y == 30 && motions >= 2 && presses == 1);
    CHECK(keys_down == 1 && last_key == 30); /* KEY_A */
    CHECK(selections_seen >= 1 && offered_text && paste_fd >= 0); /* offered as the window gained focus */
    if (paste_fd >= 0) {
        char got[8] = {0};
        serve_a_while();
        CHECK(read(paste_fd, got, sizeof got - 1) == 5 && strcmp(got, "paste") == 0); /* through the source */
        close(paste_fd);
    }
    CHECK(!wls_close_pressed(&server, id, at.x + 100, at.y + 18));
    CHECK(wls_close_pressed(&server, id, at.x + 20, at.y + CHROME_TITLE_HEIGHT / 2));
    serve_until(&closed);
    CHECK(closed);
}

static void test_a_gone_client_leaves_no_window(void) {
    stop = true;
    wls_pointer(&server, 0, 0, 0, 0); /* nothing: wakes the client's loop */
    for (int i = 0; i < 200 && the_window() != 0; i++) {
        struct timespec t = {0, 5000000L};
        wls_poll(&server);
        nanosleep(&t, NULL);
    }
}

int main(int argc, char **argv) {
    int pair[2];
    pthread_t thread;
    (void)argc;
    back = (struct canvas){calloc(W * H, 4), W, H, W};
    wallpaper = (struct canvas){calloc(W * H, 4), W, H, W};
    scene_init(&scene, back, &wallpaper);
    CHECK(wls_init(&server, &scene, NULL, argv[1] != NULL ? argv[1] : "userland/ui/displayd/data/us.xkb") == 0);
    CHECK(rio_transport_pair(pair) == 0 && wls_add_client(&server, pair[0]) == 0);
    client_fd = pair[1];
    pthread_create(&thread, NULL, client, NULL);
    RUN(test_a_window_is_drawn);
    RUN(test_the_zoom_box);
    RUN(test_pointer_and_keys);
    RUN(test_a_gone_client_leaves_no_window);
    wls_destroy(&server);
    pthread_join(thread, NULL);
    CHECK(the_window() == 0);
    free(back.px);
    free(wallpaper.px);
    return check_failures != 0;
}
