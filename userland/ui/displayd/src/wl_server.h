/* wl_server — displayd serving Wayland clients (plan E4.8), through RIO's port
 * of libwayland (third_party/c/wayland): wl_compositor, wl_shm, xdg_wm_base,
 * wl_seat and wl_output. A client's toplevel is a window in the scene like a
 * program's (framed by the server, so it can always be moved and closed); on
 * each commit the damaged part of its buffer is copied into the window's
 * surface below the title bar and the buffer is released at once, so a client
 * may reuse it straight away. Frame callbacks are answered at the next poll,
 * one frame later. Pointer and keys go to the client whose window has them,
 * keys as evdev codes under the keymap it was sent (data/us.xkb). */
#ifndef DISPLAYD_WL_SERVER_H
#define DISPLAYD_WL_SERVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <wayland-server-core.h>

#include "desktop.h"
#include "scene.h"
#include "text.h"

#define WLS_TITLE_MAX 64u

/* A client's surface; a window in the scene once it is a toplevel with a
 * buffer. Lives as long as its wl_surface. */
struct wls_surface {
    struct wls *server;
    struct wl_resource *resource, *xdg_surface, *toplevel;
    struct wl_resource *pending_buffer; /* attached, not yet committed; NULL if it went */
    struct wl_listener buffer_gone;     /* the pending buffer destroyed before the commit */
    bool attached, configured;
    struct canvas_rect pending_damage;  /* in buffer pixels; w 0: none */
    struct wl_list frames, pending_frames; /* wl_callback resources, by their links */
    uint32_t scene_id;                 /* 0: not on the screen */
    struct canvas content;              /* title bar rows, then the buffer's pixels */
    char title[WLS_TITLE_MAX];
    bool zoomed;                        /* maximized: `before` is where it was */
    struct canvas_rect before;
    /* It draws its own title bar (xdg-decoration's client_side): a bare
     * window, no tab, no title rows above its pixels. */
    bool undecorated;
    struct wl_resource *decoration;     /* its zxdg_toplevel_decoration_v1; NULL: none */
    /* Its window geometry (xdg_surface.set_window_geometry), in surface
     * pixels: set, then taken at the next commit; w 0: none given. */
    struct canvas_rect pending_geometry, geometry;
};

struct wls {
    struct wl_display *display;
    struct scene *scene;
    const struct canvas_font *font;
    struct wl_list surfaces, pointers, keyboards; /* resources, by their links */
    char *keymap;
    size_t keymap_size;
    struct wls_surface *pointer_focus, *keyboard_focus;
    uint32_t buttons, mods, placed;
    int listener;                       /* the named port clients connect through; -1: none */
    struct wl_resource *selection;      /* the data source holding the selection; NULL: none */
    struct wl_listener selection_gone;
    uint32_t selection_serial;          /* moves at each change: an older offer is stale */
    struct wl_list data_devices;        /* wl_data_device resources, by their links */
    struct wl_event_source *listening;
    /* Starts the server's drag of window `window` when its program asks to be
     * moved (a title bar it draws itself); NULL: such a request is ignored. */
    bool (*begin_move)(void *ctx, uint32_t window);
    void *move_ctx;
};

/* The rows above a surface's pixels in its window: the tab's, or none for one
 * that draws its own title bar. */
int32_t wls_title_rows(const struct wls_surface *s);

/* Ready to serve: the globals made, the keymap read from `keymap_path`
 * (NULL or unreadable: no keyboard is offered). 0, or -1. */
int wls_init(struct wls *w, struct scene *scene, const struct canvas_font *font, const char *keymap_path);
void wls_destroy(struct wls *w);

/* Clients taken from named port `port` (rio-transport.h), as they come.
 * 0, or -1 when this program cannot receive on it (no such port, not its
 * owner): Wayland then comes only through wls_add_client. */
int wls_listen(struct wls *w, const char *port);

/* A client on transport descriptor `fd` (rio-transport.h), which the
 * server now owns. 0, or -1. */
int wls_add_client(struct wls *w, int fd);

/* Requests handled, frame callbacks of the last frame answered, events sent. */
void wls_poll(struct wls *w);

/* A taskbar row for each Wayland client's window on the screen, by its
 * title; `top` is the topmost window, whose row is lit. */
void wls_tasks(const struct wls *w, struct panel_state *st, uint32_t top);

/* The pid of the Wayland client whose window scene window `id` is; 0: none. */
uint32_t wls_pid(const struct wls *w, uint32_t id);

/* Whether scene window `id` is a Wayland client's. */
bool wls_owner(const struct wls *w, uint32_t id);

/* Whether screen (x, y) is on the close button of client window `id`; with
 * a press, the client is asked to close it. */
bool wls_close_pressed(struct wls *w, uint32_t id, int32_t x, int32_t y);

/* Window `id` zoomed to the whole screen or put back, when it is a Wayland
 * toplevel's (false otherwise); and whether it is zoomed now. */
bool wls_zoom(struct wls *w, uint32_t id, bool zoom);
bool wls_zoomed(struct wls *w, uint32_t id);

/* Window `id`'s client asked to close it (xdg_toplevel.close), whatever
 * draws its title bar. False when the window is no Wayland client's. */
bool wls_ask_close(struct wls *w, uint32_t id);

/* The pointer at screen (x, y) with VNC's buttons (1 left, 2 middle, 4
 * right), over scene window `under`: enter, leave, motion and buttons for the
 * client whose content it is over. */
void wls_pointer(struct wls *w, uint32_t under, int32_t x, int32_t y, uint32_t buttons);

/* Whether screen (x, y) is on the zoom box of client window `id`; with a
 * press, the window is zoomed to the free part of the screen, or back. */
bool wls_zoom_pressed(struct wls *w, uint32_t id, int32_t x, int32_t y);

/* Keyboard focus on scene window `focus` (another's or 0: none of ours). */
void wls_focus(struct wls *w, uint32_t focus);

/* An X keysym pressed or released, for the focused client. */
void wls_key(struct wls *w, uint32_t keysym, bool down);

/* ── between the server's parts (wl_server.c, wl_surface.c, wl_shell.c, wl_seat.c) ── */

struct wls_surface *wls_surface_of_window(const struct wls *w, uint32_t id);
void wls_surface_commit(struct wls_surface *s);
void wls_surface_unmap(struct wls_surface *s);
void wls_surface_titled(struct wls_surface *s);
uint32_t wls_now_ms(void);
int wls_compositor_init(struct wls *w);
void wls_shell_first_commit(struct wls_surface *s);
void wls_shell_close(struct wls_surface *s);
void wls_shell_zoom(struct wls_surface *s, bool zoom);

/* A window that just opened, kept where its title bar can be reached: zoomed
 * when too large for the free part of the screen, moved in when it hangs out. */
void wls_shell_keep_on_screen(struct wls_surface *s);
void wls_shell_reconfigure(struct wls_surface *s);
void wls_shell_move(struct wls_surface *s);
int wls_shell_init(struct wls *w);
void wls_surface_decoration_changed(struct wls_surface *s);
int wls_decoration_init(struct wls *w);
int wls_seat_init(struct wls *w);
int wls_data_init(struct wls *w);
/* The selection offered to `client`'s data devices (as it gains focus). */
void wls_data_offer_to(struct wls *w, struct wl_client *client);
void wls_seat_forget(struct wls *w, struct wls_surface *s);

/* The evdev code of a keysym on the US keymap; 0 for one it does not have. */
uint32_t wls_evdev_of_keysym(uint32_t keysym);

#endif
