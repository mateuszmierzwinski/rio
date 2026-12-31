/* window_proto — programs' windows on displayd (plan E4.6), in named shared
 * areas (plan X1.4). Shared by displayd and libui: change both together.
 *
 *   core.servers.display.windows     the control area: WINDOW_SLOTS connections
 *   core.servers.display.surface.<n> connection n's pixels: WINDOW_SURFACE_BYTES
 *
 * A program claims a free connection with a compare-and-swap on its state,
 * then puts requests in `request` (create a window, it changed, retitle,
 * close) and reads events from `event` (pointer, key, close asked). Each side
 * bumps a futex word when it writes; displayd never waits on a program.
 *
 * A window's pixels live in the connection's surface area at an offset the
 * program chooses: premultiplied ARGB, `stride` pixels a row, the window's
 * size. displayd composes from them directly. **Everything a program writes
 * is checked by displayd before it is used**: a window must lie inside the
 * program's own surface area, sizes are bounded, strings are cut at their
 * room, counters may not run further apart than their ring. A program that
 * lies gets its request refused, and only ever affects its own windows. */
#ifndef RIO_WINDOW_PROTO_H
#define RIO_WINDOW_PROTO_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define WINDOW_CONTROL_NAME "core.servers.display.windows"
#define WINDOW_CONTROL_DEVICE "/dev/area/" WINDOW_CONTROL_NAME
#define WINDOW_SURFACE_PREFIX "/dev/area/core.servers.display.surface."
#define WINDOW_MAGIC 0x574f4952u /* "RIOW" */
#define WINDOW_VERSION 1u
#define WINDOW_SLOTS 4u
#define WINDOW_SURFACE_BYTES (32u << 20) /* a 1080p window twice (it is resized into a new part), a second window, pop-ups */
#define WINDOW_RING 64u
#define WINDOW_TITLE_MAX 48u
#define WINDOW_SIDE_MAX 2048
#define WINDOW_TABS 8u        /* the small tabs a window may show beside its own */
#define WINDOW_TAB_NEW WINDOW_TABS /* EV_TAB's x for the "+" box after them */
#define WINDOW_TAB_LABEL 24u  /* a small tab's name, with its end */

/* FREE: anybody's to claim. TAKEN: a program's (its pid 0 for the instant
 * between its claim and its name). LEAVING: its program said goodbye; the
 * server closes its windows and frees it. */
enum window_slot_state { SLOT_FREE = 0, SLOT_TAKEN = 1, SLOT_LEAVING = 2 };

enum window_request_kind {
    REQ_CREATE = 1,  /* handle, w, h, offset, stride, title: a new window */
    REQ_DAMAGE = 2,  /* handle, x, y, w, h: these pixels changed */
    REQ_TITLE = 3,   /* handle, title */
    REQ_CLOSE = 4,   /* handle */
    REQ_RESIZE = 5,  /* handle, w, h, offset, stride: the window's new size and pixels */
    REQ_RESIZABLE = 6, /* handle: the program answers EV_CONFIGURE for it (a zoom box, maximizing) */
    REQ_TAB = 7,     /* handle, x: which small tab, y: a window_tab_state, w: its colour (0x00RRGGBB, 0: none), h: 1 if it has a close box while it is the active one, title: its name */
    /* handle, x, y, w, h, offset, stride, reserved[0]: a pop-up of the
     * program's window `reserved[0]` (a menu, a list, a tip), its top left
     * `x`, `y` from that window's: no tab, no frame, on top, never moved by
     * the desktop. Answered with EV_CREATED; closed with REQ_CLOSE. */
    REQ_POPUP = 8,
    /* handle, w, h, offset, stride; x, y, reserved[0], reserved[1]: the
     * rectangle that differs from what was shown (a width of 0: all of it);
     * reserved[2]: 1 when the picture's fourth byte is no alpha (XRGB: a
     * window's content, opaque), 0 when it is (a pop-up seen through).
     *
     * The window's picture is now the one at `offset`, the size it has,
     * **drawn by the GPU** into a part of the surface the kernel gave as a
     * GPU buffer (NAMEDAREA_IOC_GPU_PART). A program that draws so keeps two
     * pictures and shows the finished one; what it drew into a picture since
     * that picture was last shown lies within this show's rectangle and the
     * one before's. The desktop makes those rows fresh for reading and
     * composes the rectangle. */
    REQ_SHOW = 10,
    /* handle, offset: the window's content said as a list (canvas/list.h, plan
     * E2.17): at `offset` of the program's surface lies a struct window_said,
     * then its items (80 bytes each, struct canvas_item), then its words. The
     * list is the whole of the content under the tab, and is copied when the
     * request is taken; the display server draws the window from it and reads
     * its pixels no more on the GPU. A new size wants a new saying. x: 1 when
     * the program drew no pixels for this content (it only said it): the
     * display server then draws them itself in the few cases a processor
     * needs them. */
    REQ_SAY = 11,
    /* x: a window of anybody's, by its number in WINDOW_LIST_PATH: brought to
     * the front (a task manager's "Switch To"). A number that is no window's
     * does nothing. */
    REQ_ACTIVATE = 12,
    /* handle, x: 1 the window takes the whole screen (a film: Matt,
     * 2026-12-29, "Double click on video should fullscreen it"), 0 it goes
     * back to where and what it was. For a window that said REQ_RESIZABLE:
     * the new size comes as EV_CONFIGURE, as for maximizing: the screen's
     * width, and its height plus the rows the window's tab stands on, which
     * are then above the screen's top (the program draws below them as it
     * always does, and that is the whole screen). The panel goes under the
     * windows meanwhile. */
    REQ_FULLSCREEN = 13,
    REQ_CURSOR = 9,  /* handle, x: a window_pointer: the pointer's shape while it is over this window's content */
};

/* The open windows, written by the display server when the list changes: a
 * line a window, "<number> <owner's pid> <title>". The pid is 0 when the
 * owner is not known. */
#define WINDOW_LIST_PATH "/run/displayd.windows"

/* REQ_CURSOR's x. Anything else is the arrow. */
enum window_pointer { POINTER_ARROW = 0, POINTER_TEXT = 1, POINTER_LINK = 2 };
#define POINTER_SHAPES 3u

/* A small tab beside a window's own (a program's tabs, as a terminal's
 * sessions): not there, there, or there and the one showing. Making one
 * active makes the window's others not. */
enum window_tab_state { TAB_GONE = 0, TAB_SHOWN = 1, TAB_ACTIVE = 2 };

enum window_event_kind {
    EV_POINTER = 1,  /* handle, x, y (in the window), buttons */
    EV_KEY = 2,      /* handle, keysym, down */
    EV_CLOSE = 3,    /* handle: its close button was pressed */
    EV_CREATED = 4,  /* handle, ok: what became of a create */
    EV_RESIZED = 5,  /* handle, ok: what became of a resize */
    EV_CONFIGURE = 6, /* handle, x, y: the desktop asks for a window x wide and y high (the program resizes, if it will) */
    EV_TAB = 8,      /* handle, x: the small tab pressed, or WINDOW_TAB_NEW for the "+" (the program switches, or opens one); y: 1 when the press was on the tab's close box (the program closes it) */
    EV_SHOWN = 9,    /* handle: the picture of its last REQ_SHOW has been composed, and the desktop reads the one before
                      * it no more: the program may draw into that one again */
    EV_PAD = 10,     /* a game controller moved, came or went (pads.h says what each word holds); to the window in front */
    EV_LOOK = 7,     /* the look changed (the control's `look`): the program draws itself again in it */
};

/* What lies where a REQ_SAY points. */
struct window_said {
    uint32_t items, words_bytes;
};
#define WINDOW_SAID_ITEMS 2048u       /* at most */
#define WINDOW_SAID_WORDS (64u << 10) /* bytes of words at most */
#define WINDOW_SAID_ITEM_BYTES 80u    /* sizeof(struct canvas_item) */
/* Room a program that says keeps at the top of its surface for the list. */
#define WINDOW_SAID_BYTES (256u << 10)

struct window_request { /* 96 bytes */
    uint32_t kind, handle;
    int32_t x, y, w, h;
    uint32_t offset, stride;
    char title[WINDOW_TITLE_MAX];
    uint32_t reserved[4];
};

struct window_event { /* 32 bytes */
    uint32_t kind, handle;
    int32_t x, y;
    uint32_t buttons, keysym, down, ok;
};

struct window_slot {
    _Atomic uint32_t state;
    uint32_t pid;
    _Atomic uint32_t requests_written, requests_read, request_wake;
    _Atomic uint32_t events_written, events_read, event_wake;
    uint32_t reserved[8];
    struct window_request request[WINDOW_RING];
    struct window_event event[WINDOW_RING];
};

struct window_control {
    uint32_t magic, version;
    _Atomic uint32_t server; /* displayd's pid while it serves, 0 otherwise */
    _Atomic uint32_t look;   /* how things are drawn now, light or dark and in what shade: a look word (canvas/src/look.h); 0 plain day */
    uint32_t reserved[12];
    struct window_slot slot[WINDOW_SLOTS];
};

/* The control area's size, as its policy entry must give it (size=64K): the
 * layout above rounded up, with room to grow. Both sides map exactly this. */
#define WINDOW_CONTROL_BYTES ((size_t)64 * 1024u)
_Static_assert(sizeof(struct window_request) == 96u, "the request's layout");
_Static_assert(sizeof(struct window_event) == 32u, "the event's layout");
_Static_assert(sizeof(struct window_control) <= WINDOW_CONTROL_BYTES, "the control area holds the layout");

#endif
