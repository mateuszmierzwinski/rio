/* clients — programs' windows on the desktop (plan E4.6): displayd's side of
 * the window protocol (userland/ui/protocol/window_proto.h). Each frame the
 * connections' requests are read, each checked before it is used, and the
 * windows made, changed or closed in the scene; pointer and key events go to
 * the program whose window has them; a dead program's windows are closed. */
#ifndef DISPLAYD_CLIENTS_H
#define DISPLAYD_CLIENTS_H

#include "list.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "chrome.h"
#include "desktop.h"
#include "scene.h"
#include "text.h"
#include "pads.h"
#include "window_proto.h"

#define CLIENT_WINDOWS_MAX 8u

struct client_window {
    uint32_t handle;   /* the program's name for it; 0: unused */
    uint32_t scene_id;
    char title[WINDOW_TITLE_MAX];
    bool resizable;           /* its program answers EV_CONFIGURE (REQ_RESIZABLE) */
    bool zoomed;              /* asked to fill the screen */
    struct canvas_rect before; /* its place and size before that */
    struct chrome_tabs tabs;   /* its program's small tabs (REQ_TAB) */
    bool popup;                /* a pop-up of another window (REQ_POPUP): bare, with no tab to draw or press */
    uint32_t popup_of;         /* that window's handle: keys meant for a pop-up are its window's */
    uint32_t pointer;          /* a window_pointer: the shape over its content (REQ_CURSOR) */
    uint64_t damages;          /* how often its program said its pixels changed */
    int32_t shown_h;           /* REQ_SHOW: the height the last one had (0: none yet) */
    int32_t shown_from, shown_to; /* and the rows it said had changed */
    struct canvas_list said;      /* REQ_SAY: its content as a list, copied out of its program's memory; items NULL: none */
};

struct client {
    uint32_t *surface; /* the connection's surface area, mapped, as pixels; NULL: none */
    uint32_t pid;
    struct client_window win[CLIENT_WINDOWS_MAX];
};

/* What `clients` needs from around it: ports, so the core stays testable. */
struct clients_ports {
    bool (*alive)(uint32_t pid);
    void (*wake)(_Atomic uint32_t *word); /* a shared futex wake; NULL: none */
    /* Bytes of connection `slot`'s surface the GPU drew, made fresh for
     * reading (the kernel drops them from the caches); NULL: none drawn so. */
    void (*fresh)(uint32_t slot, uint32_t offset, uint32_t bytes);
    /* A program asks that its window `id` take the whole screen, or give it
     * back (REQ_FULLSCREEN); NULL: nobody to ask, the request does nothing. */
    void (*fullscreen)(uint32_t id, bool on);
};

struct clients {
    struct window_control *control; /* NULL: no programs' windows */
    struct client client[WINDOW_SLOTS];

    struct scene *scene;
    const struct canvas_font *font;
    struct clients_ports ports;
    uint32_t placed; /* windows placed so far: where the next cascades to */
};

/* Ready to serve programs: the control area and each connection's surface
 * mapped by the caller and given here (the scene's windows point into them). */
void clients_init(struct clients *c, struct window_control *control, uint32_t *const surfaces[WINDOW_SLOTS],
                  struct scene *scene, const struct canvas_font *font, struct clients_ports ports);

/* The look changed (a look word, look.h): it is put where programs read it,
 * and each connected one is told to draw itself again. */
void clients_look(struct clients *c, uint32_t word);

/* Every connection's new requests handled, dead programs' windows closed. */
void clients_poll(struct clients *c);

/* The pid of the program whose window scene window `id` is; 0: not one of these. */
uint32_t clients_pid(const struct clients *c, uint32_t id);

/* A taskbar row for each program's window, by its title; `top` is the
 * topmost window, whose row is lit. */
void clients_tasks(const struct clients *c, struct panel_state *st, uint32_t top);

/* Whether scene window `id` is a program's: true with its connection and handle. */
bool clients_owner(const struct clients *c, uint32_t id, uint32_t *slot, uint32_t *handle);

/* The pointer at screen (x, y) with these buttons, over scene window `id`:
 * the program's content gets an EV_POINTER (in its window's coordinates), a
 * press on the close button an EV_CLOSE. Nothing for a window not a program's. */
void clients_pointer(struct clients *c, uint32_t id, int32_t x, int32_t y, uint32_t buttons);

/* The pointer's shape (a window_pointer) at screen row `y` over scene window
 * `id`: what its program asked for over its content, the arrow over its tab
 * row and over anything that is no program's window. */
uint32_t clients_pointer_shape(const struct clients *c, uint32_t id, int32_t y);

/* How often scene window `id`'s program has said its pixels changed (0 for
 * a window that is no program's): who times a key to its picture reads it
 * at the key and again at each frame's end. */
uint64_t clients_damages_of(const struct clients *c, uint32_t id);

/* Program window `id` zoomed to `area` or put back where and as large as it
 * was: moved at once and its program asked for the size (EV_CONFIGURE), which
 * it takes with a resize of its own. False when the window is no program's,
 * or its program does not resize it. And whether it is zoomed now. */
bool clients_zoom(struct clients *c, uint32_t id, bool zoom, struct canvas_rect area);
bool clients_zoomed(const struct clients *c, uint32_t id);

/* Whether screen (x, y) is on the zoom box of program window `id` (one its
 * program resizes; others have none). */
bool clients_on_zoom(const struct clients *c, uint32_t id, int32_t x, int32_t y);

/* Program window `id` asked to close (an EV_CLOSE: the program decides), as
 * by its close button. False when the window is no program's. */
bool clients_ask_close(struct clients *c, uint32_t id);

/* A press at screen (x, y) on one of program window `id`'s small tabs, or
 * the "+" after them: its program is told (EV_TAB) and true comes back. */
bool clients_tab_pressed(struct clients *c, uint32_t id, int32_t x, int32_t y);

/* Whether screen (x, y) is on the close button of program window `id`. */
bool clients_on_close(const struct clients *c, uint32_t id, int32_t x, int32_t y);

/* A key for the program whose window `id` is (the focus). */
void clients_key(struct clients *c, uint32_t id, uint32_t keysym, bool down);

/* A game controller's change for the program whose window `id` is (the
 * focus): pad `n` as it is now (protocol/pads.h). */
void clients_pad(struct clients *c, uint32_t id, uint32_t n, const struct pad *p);

#endif
