/* wl_seat — the pointer and keyboard as Wayland clients see them (plan E4.8),
 * and the one output. Events go to the resources of the client whose surface
 * has the focus; keys arrive as X keysyms (from vncd) and leave as evdev codes
 * with the modifier state, under the keymap each keyboard was sent. */
#define _GNU_SOURCE /* memfd_create, file seals */
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-server.h>

#include "chrome.h"
#include "wl_server.h"

#define SEAT_VERSION 7
#define OUTPUT_VERSION 3
#define BTN_LEFT 0x110
#define BTN_RIGHT 0x111
#define BTN_MIDDLE 0x112
#define MOD_SHIFT 1u   /* the keymap's real modifiers: Shift */
#define MOD_CONTROL 4u /* Control */
#define MOD_ALT 8u     /* Mod1 */

static void unlink_resource(struct wl_resource *r) { wl_list_remove(wl_resource_get_link(r)); }

static void release(struct wl_client *c, struct wl_resource *r) {
    (void)c;
    wl_resource_destroy(r);
}

/* ── which resources an event goes to ──────────────────────────────────── */

static bool same_client(struct wl_resource *a, const struct wls_surface *s) {
    return s != NULL && wl_resource_get_client(a) == wl_resource_get_client(s->resource);
}

/* ── the pointer ───────────────────────────────────────────────────────── */

static void set_cursor(struct wl_client *c, struct wl_resource *r, uint32_t serial, struct wl_resource *surface,
                       int32_t x, int32_t y) {
    (void)c, (void)r, (void)serial, (void)surface, (void)x, (void)y; /* displayd draws one cursor for all */
}

static const struct wl_pointer_interface pointer_impl = {.set_cursor = set_cursor, .release = release};

static void pointer_enter_leave(struct wls *w, struct wls_surface *s, bool enter, wl_fixed_t sx, wl_fixed_t sy) {
    struct wl_resource *p;
    uint32_t serial = wl_display_next_serial(w->display);
    wl_resource_for_each (p, &w->pointers) {
        if (!same_client(p, s)) {
            continue;
        }
        if (enter) {
            wl_pointer_send_enter(p, serial, s->resource, sx, sy);
        } else {
            wl_pointer_send_leave(p, serial, s->resource);
        }
        if (wl_resource_get_version(p) >= WL_POINTER_FRAME_SINCE_VERSION) {
            wl_pointer_send_frame(p);
        }
    }
}

static uint32_t button_code(uint32_t bit) {
    return bit == 1u ? BTN_LEFT : bit == 2u ? BTN_MIDDLE : BTN_RIGHT;
}

/* Motion, and each button that changed, then a frame. */
static void pointer_moved(struct wls *w, struct wls_surface *s, wl_fixed_t sx, wl_fixed_t sy, uint32_t buttons) {
    struct wl_resource *p;
    uint32_t now = wls_now_ms(), changed = buttons ^ w->buttons;
    wl_resource_for_each (p, &w->pointers) {
        if (!same_client(p, s)) {
            continue;
        }
        wl_pointer_send_motion(p, now, sx, sy);
        for (uint32_t bit = 1u; bit <= 4u; bit <<= 1) {
            if ((changed & bit) != 0) {
                wl_pointer_send_button(p, wl_display_next_serial(w->display), now, button_code(bit),
                                       (buttons & bit) != 0 ? WL_POINTER_BUTTON_STATE_PRESSED
                                                            : WL_POINTER_BUTTON_STATE_RELEASED);
            }
        }
        if (wl_resource_get_version(p) >= WL_POINTER_FRAME_SINCE_VERSION) {
            wl_pointer_send_frame(p);
        }
    }
}

/* Screen (x, y) in surface s's own coordinates (its content's origin is
 * below the title bar); false when it is not on the screen. */
static bool surface_point(const struct wls *w, const struct wls_surface *s, int32_t x, int32_t y, int32_t *sx,
                          int32_t *sy) {
    struct canvas_rect at;
    if (scene_place(w->scene, s->scene_id, &at) != 0) {
        return false;
    }
    *sx = x - at.x, *sy = y - at.y - wls_title_rows(s);
    return true;
}

/* Who has the pointer: the surface holding a press, else the one whose
 * content is under it (not its title bar: that is the server's). */
static struct wls_surface *pointer_target(struct wls *w, uint32_t under, int32_t x, int32_t y, int32_t *sx,
                                          int32_t *sy) {
    struct wls_surface *s = w->buttons != 0 ? w->pointer_focus : wls_surface_of_window(w, under);
    if (s == NULL || !surface_point(w, s, x, y, sx, sy) || (w->buttons == 0 && *sy < 0)) {
        return NULL;
    }
    return s;
}

static void move_pointer_focus(struct wls *w, struct wls_surface *s, int32_t sx, int32_t sy) {
    if (w->pointer_focus != NULL) {
        pointer_enter_leave(w, w->pointer_focus, false, 0, 0);
    }
    if (s != NULL) {
        pointer_enter_leave(w, s, true, wl_fixed_from_int(sx), wl_fixed_from_int(sy));
    }
    w->pointer_focus = s;
}

void wls_pointer(struct wls *w, uint32_t under, int32_t x, int32_t y, uint32_t buttons) {
    int32_t sx = 0, sy = 0;
    struct wls_surface *s = pointer_target(w, under, x, y, &sx, &sy);
    if (s != w->pointer_focus) {
        move_pointer_focus(w, s, sx, sy);
    }
    if (s != NULL) {
        pointer_moved(w, s, wl_fixed_from_int(sx), wl_fixed_from_int(sy), buttons);
    }
    w->buttons = s != NULL ? buttons : 0u;
}

bool wls_zoom(struct wls *w, uint32_t id, bool zoom) {
    struct wls_surface *s = wls_surface_of_window(w, id);
    if (s == NULL || s->toplevel == NULL) {
        return false;
    }
    wls_shell_zoom(s, zoom);
    return true;
}

bool wls_zoomed(struct wls *w, uint32_t id) {
    const struct wls_surface *s = wls_surface_of_window(w, id);
    return s != NULL && s->zoomed;
}

bool wls_ask_close(struct wls *w, uint32_t id) {
    struct wls_surface *s = wls_surface_of_window(w, id);
    if (s == NULL) {
        return false;
    }
    wls_shell_close(s);
    return true;
}

bool wls_close_pressed(struct wls *w, uint32_t id, int32_t x, int32_t y) {
    struct wls_surface *s = wls_surface_of_window(w, id);
    struct canvas_rect at;
    if (s == NULL || s->undecorated || scene_place(w->scene, id, &at) != 0 || !chrome_on_close(x - at.x, y - at.y)) {
        return false;
    }
    wls_shell_close(s);
    return true;
}

bool wls_zoom_pressed(struct wls *w, uint32_t id, int32_t x, int32_t y) {
    struct wls_surface *s = wls_surface_of_window(w, id);
    const struct window *win = NULL;
    struct canvas_rect at;
    if (s == NULL || s->toplevel == NULL || s->undecorated || scene_place(w->scene, id, &at) != 0) {
        return false;
    }
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX && win == NULL; i++) {
        win = w->scene->window[i].id == id ? &w->scene->window[i] : NULL;
    }
    if (win == NULL || !chrome_on_zoom(&win->tab, x - at.x, y - at.y)) {
        return false;
    }
    wls_shell_zoom(s, !s->zoomed);
    return true;
}

/* ── the keyboard ──────────────────────────────────────────────────────── */

static const struct wl_keyboard_interface keyboard_impl = {.release = release};

/* The keymap, as a sealed memory file each keyboard maps for itself. */
static void send_keymap(struct wls *w, struct wl_resource *k) {
    int fd = memfd_create("rio-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0 || write(fd, w->keymap, w->keymap_size) != (ssize_t)w->keymap_size) {
        if (fd >= 0) {
            close(fd);
        }
        return;
    }
    /* Its size first, then its bytes: minikern keeps size seals and refuses
     * the write seal (kernel/src/kernel/memfd.h), Linux keeps both. */
    (void)fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW);
    (void)fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE);
    (void)fcntl(fd, F_ADD_SEALS, F_SEAL_SEAL);
    wl_keyboard_send_keymap(k, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, (uint32_t)w->keymap_size);
    close(fd);
}

static void send_focus(struct wls *w, struct wl_resource *k, struct wls_surface *s, bool enter) {
    struct wl_array keys;
    uint32_t serial = wl_display_next_serial(w->display);
    if (!enter) {
        wl_keyboard_send_leave(k, serial, s->resource);
        return;
    }
    wl_array_init(&keys);
    wl_keyboard_send_enter(k, serial, s->resource, &keys);
    wl_array_release(&keys);
    wl_keyboard_send_modifiers(k, wl_display_next_serial(w->display), w->mods, 0, 0, 0);
}

static void keyboards_focus(struct wls *w, struct wls_surface *s, bool enter) {
    struct wl_resource *k;
    wl_resource_for_each (k, &w->keyboards) {
        if (same_client(k, s)) {
            send_focus(w, k, s, enter);
        }
    }
}

void wls_focus(struct wls *w, uint32_t focus) {
    struct wls_surface *s = wls_surface_of_window(w, focus);
    if (s == w->keyboard_focus) {
        return;
    }
    if (w->keyboard_focus != NULL) {
        keyboards_focus(w, w->keyboard_focus, false);
    }
    w->keyboard_focus = s;
    if (s != NULL) {
        wls_data_offer_to(w, wl_resource_get_client(s->resource)); /* the protocol: just before the focus */
        keyboards_focus(w, s, true);
    }
}

/* The modifier a keysym is (Shift, Control, Alt, left or right), or 0. */
static uint32_t modifier_of(uint32_t keysym) {
    switch (keysym) {
    case 0xffe1: case 0xffe2: return MOD_SHIFT;
    case 0xffe3: case 0xffe4: return MOD_CONTROL;
    case 0xffe9: case 0xffea: return MOD_ALT;
    default: return 0u;
    }
}

void wls_key(struct wls *w, uint32_t keysym, bool down) {
    struct wl_resource *k;
    uint32_t code = wls_evdev_of_keysym(keysym), mod = modifier_of(keysym), now = wls_now_ms();
    struct wls_surface *s = w->keyboard_focus;
    w->mods = down ? w->mods | mod : w->mods & ~mod;
    if (code == 0 || s == NULL) {
        return;
    }
    wl_resource_for_each (k, &w->keyboards) {
        if (!same_client(k, s)) {
            continue;
        }
        wl_keyboard_send_key(k, wl_display_next_serial(w->display), now, code,
                             down ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
        if (mod != 0) {
            wl_keyboard_send_modifiers(k, wl_display_next_serial(w->display), w->mods, 0, 0, 0);
        }
    }
}

/* A surface going away takes the foci it had. */
void wls_seat_forget(struct wls *w, struct wls_surface *s) {
    if (w->pointer_focus == s) {
        w->pointer_focus = NULL, w->buttons = 0;
    }
    if (w->keyboard_focus == s) {
        w->keyboard_focus = NULL;
    }
}

/* ── wl_seat ───────────────────────────────────────────────────────────── */

/* A new device resource, listed for events and unlisted when it goes. */
static struct wl_resource *device(struct wl_client *c, struct wl_resource *seat, const struct wl_interface *iface,
                                  const void *impl, struct wl_list *list, uint32_t id) {
    struct wl_resource *r = wl_resource_create(c, iface, wl_resource_get_version(seat), id);
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return NULL;
    }
    wl_resource_set_implementation(r, impl, NULL, unlink_resource);
    wl_list_insert(list, wl_resource_get_link(r));
    return r;
}

static void get_pointer(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wls *w = wl_resource_get_user_data(r);
    (void)device(c, r, &wl_pointer_interface, &pointer_impl, &w->pointers, id);
}

static void get_keyboard(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wls *w = wl_resource_get_user_data(r);
    struct wl_resource *k = device(c, r, &wl_keyboard_interface, &keyboard_impl, &w->keyboards, id);
    if (k == NULL || w->keymap == NULL) {
        return;
    }
    send_keymap(w, k);
    if (wl_resource_get_version(k) >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION) {
        wl_keyboard_send_repeat_info(k, 25, 600); /* 25 a second, after 600 ms */
    }
    if (same_client(k, w->keyboard_focus)) {
        send_focus(w, k, w->keyboard_focus, true);
    }
}

/* No touch screen: a touch object that never sends anything. */
static const struct wl_touch_interface touch_impl = {.release = release};

static void get_touch(struct wl_client *c, struct wl_resource *r, uint32_t id) {
    struct wl_resource *t = wl_resource_create(c, &wl_touch_interface, wl_resource_get_version(r), id);
    if (t == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(t, &touch_impl, NULL, NULL);
}

static const struct wl_seat_interface seat_impl = {
    .get_pointer = get_pointer, .get_keyboard = get_keyboard, .get_touch = get_touch, .release = release,
};

static void bind_seat(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    struct wls *w = data;
    struct wl_resource *r = wl_resource_create(c, &wl_seat_interface, (int)version, id);
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(r, &seat_impl, w, NULL);
    wl_seat_send_capabilities(r, WL_SEAT_CAPABILITY_POINTER | (w->keymap != NULL ? WL_SEAT_CAPABILITY_KEYBOARD : 0));
    if (version >= WL_SEAT_NAME_SINCE_VERSION) {
        wl_seat_send_name(r, "seat0");
    }
}

/* ── wl_output: the one screen ─────────────────────────────────────────── */

static const struct wl_output_interface output_impl = {.release = release};

static void bind_output(struct wl_client *c, void *data, uint32_t version, uint32_t id) {
    struct wls *w = data;
    struct wl_resource *r = wl_resource_create(c, &wl_output_interface, (int)version, id);
    int32_t width = w->scene->back.width, height = w->scene->back.height;
    if (r == NULL) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(r, &output_impl, w, NULL);
    wl_output_send_geometry(r, 0, 0, 0, 0, WL_OUTPUT_SUBPIXEL_UNKNOWN, "RIO", "HDMI", WL_OUTPUT_TRANSFORM_NORMAL);
    wl_output_send_mode(r, WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED, width, height, 60000);
    if (version >= WL_OUTPUT_SCALE_SINCE_VERSION) {
        wl_output_send_scale(r, 1);
    }
    if (version >= WL_OUTPUT_DONE_SINCE_VERSION) {
        wl_output_send_done(r);
    }
}

int wls_seat_init(struct wls *w) {
    return wl_global_create(w->display, &wl_seat_interface, SEAT_VERSION, w, bind_seat) != NULL &&
                   wl_global_create(w->display, &wl_output_interface, OUTPUT_VERSION, w, bind_output) != NULL
               ? 0
               : -1;
}
