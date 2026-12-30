/* ui — libui, a program's side of RIO's windows (plan E4.6, X2.1: our own
 * small C toolkit). Connect, open windows, draw into them with canvas, say
 * what changed, take events. The program must be a member of the window
 * areas' policy entries (plan X1.4).
 *
 * A window's canvas is the whole window; the server draws the title bar and
 * the frame over its top CHROME_TITLE (24) rows, so a program draws its
 * content from `content_top` down. */
#ifndef RIO_UI_H
#define RIO_UI_H

#include <stdint.h>

#include "canvas.h"
#include "list.h"
#include "window_proto.h"

/* A program's paper is its window's frosted glass, which the server draws:
 * the program clears to this and draws its content on it, inside the
 * decoration, as one sheet with the tab (Matt, 2026-12-23: an opaque paper of
 * its own lay over the frame). */
#define UI_PAPER 0x00000000u
#define UI_CONTENT_TOP 24

struct ui {
    struct window_control *control;
    struct window_slot *slot;
    uint32_t *surface; /* the connection's surface area, as pixels */
    uint32_t index;        /* which connection */
    uint32_t next_offset;  /* where the next window's pixels go in the surface area */
    uint32_t next_handle;
    uint32_t windows;      /* how many this program opened: one may be resized over and over (ui_window_resize) */
    uint32_t server;       /* the server's pid when this connected: another one is not ours */
    /* The window's content as a list (ui_draw_begin .. ui_draw_end), kept in
     * the top WINDOW_SAID_BYTES of the surface area, where no window's pixels
     * are put. `says`: RIO_SAY is set, the opt-in while this is new. */
    struct canvas_list said;
    uint32_t says; /* 0: no; 1: said and drawn; 2: said only, nothing rasterised here */
    bool only_wanted; /* RIO_SAY=2: a redraw that had to be drawn is followed by one that tries saying only again */
};

/* **A program draws into pixels of its own, and what it reports as changed
 * is put into the shared area in one pass** (2026-12-29). The desktop
 * composes from the shared area at any moment: drawn into directly, a list
 * being scrolled or a picture being scaled was seen half made, as dashes of
 * the rows before (Matt's photographs of WebCam and of Task Manager). A
 * change is therefore on the screen only after ui_damage names it. */
struct ui_window {
    uint32_t handle;
    struct canvas canvas; /* the window's pixels as the program draws them: its own memory */
    struct canvas shown;  /* the same in the shared surface area, as the desktop reads them */
};

/* The pixels of `r` copied from what was drawn to what is shown, row by row;
 * what of `r` lies outside either is left out. */
void ui_copy_shown(struct canvas *shown, const struct canvas *drawn, struct canvas_rect r);

/* 0, or -1 with errno: ENOENT no server (or not running), EACCES not a member,
 * EBUSY every connection taken. */
int ui_connect(struct ui *u);

/* A window w x h titled `title`; waits up to a second for the server to say
 * it was made. 0, or -1 with errno: ENOSPC no room left in the surface area,
 * EINVAL refused by the server, ETIMEDOUT no answer. */
int ui_window_open(struct ui *u, struct ui_window *w, int32_t width, int32_t height, const char *title);

/* The window made width x height, its pixels moved to other room in the
 * surface area (the program draws it again after). 0, or -1 with errno as
 * ui_window_open. A program's only window may be resized without end, each
 * time into the area's other half, while it fits in a half (ENOSPC past
 * that); with more windows each resize takes fresh room, until none is left. */
int ui_window_resize(struct ui *u, struct ui_window *w, int32_t width, int32_t height);

/* Says the program resizes this window when asked (an EV_CONFIGURE event,
 * its x and y the width and height wanted): the desktop then gives it a zoom
 * box and maximizes it. */
void ui_window_resizable(struct ui *u, const struct ui_window *w);

/* Asks the desktop to show this window over the whole screen, its tab off
 * the top and the panel under it (REQ_FULLSCREEN), or to put it back. The
 * window must have said it is resizable. 0, or -1 when the request could
 * not be sent. */
int ui_window_fullscreen(struct ui *u, const struct ui_window *w, bool on);

/* One of the window's small tabs, shown beside its own tab by the desktop
 * (a program's tabs: a terminal's sessions): `index` below WINDOW_TABS,
 * `state` TAB_GONE, TAB_SHOWN or TAB_ACTIVE, `colour` 0x00RRGGBB or 0 for
 * none, `label` its name. A press on one comes back as EV_TAB with its
 * index in x, WINDOW_TAB_NEW for the "+" after them. */
void ui_window_tab(struct ui *u, const struct ui_window *w, uint32_t index, enum window_tab_state state,
                   uint32_t colour, const char *label);

/* Window `number` of the display server's list (WINDOW_LIST_PATH, anybody's
 * window) brought to the front: a task manager's "Switch To". */
void ui_activate(struct ui *u, uint32_t number);

/* These pixels of the window changed. */
void ui_damage(struct ui *u, const struct ui_window *w, struct canvas_rect r);

/* **Around a redraw of all of a window's content** (plan E2.17): what the
 * canvas's calls draw into the window between the two is also said as a
 * list, and at the end the display server is told the list (REQ_SAY). It
 * then draws the window from the list on the GPU, glyphs from its atlas, and
 * no longer takes the window's pixels there; the program draws its pixels
 * as before, for the server's processor path. Only a redraw of everything
 * under the tab may be said: the list is the whole content. One that did
 * not fit the list's room is not said, and the window is its pixels again.
 * Nothing happens without RIO_SAY in the environment. The program's fonts
 * must have said which they are (canvas_font_is).
 *
 * **RIO_SAY=2: said only.** Nothing is rasterised between the two calls: the
 * canvas's calls only add to the list, and the display server makes the
 * pixels itself in the few cases a processor needs them. `ui_draw_end` is
 * then false when the content could not be said (too much for the list, a
 * font that is not the system's, a picture): nothing was drawn, and the
 * caller draws once more, which rasterises; the redraw after that tries
 * saying only again:
 *
 *     do { ui_draw_begin(u, w); ...draw everything...; } while (!ui_draw_end(u, w)); */
void ui_draw_begin(struct ui *u, struct ui_window *w);
bool ui_draw_end(struct ui *u, struct ui_window *w);

/* The next event, waiting up to timeout_ms: 1 with *ev, 0 none came, -1 the
 * server is gone, or was replaced by another (which knows nothing of this
 * program and gives its connection to the next one: a program that stayed
 * would read that one's events). On -1 the program closes. */
int ui_next_event(struct ui *u, struct window_event *ev, int timeout_ms);

void ui_window_close(struct ui *u, struct ui_window *w);
void ui_disconnect(struct ui *u);

#endif
