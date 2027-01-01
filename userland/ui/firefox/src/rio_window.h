/* SPDX-License-Identifier: MIT
 *
 * rio_window — a window of RIO's desktop for Firefox's headless widget
 * (docs/ui/firefox-port.md, stage 2): displayd's window protocol
 * (userland/ui/protocol/window_proto.h) spoken directly, with no GTK and no
 * Wayland. Free of Gecko: the widget's patch is the only code that knows
 * both sides. C, because the protocol's header is (atomics); its interface
 * is for C++.
 *
 * One connection serves the whole process. A window's pixels are the
 * content below the desktop's tab (premultiplied ARGB: B8G8R8A8 bytes). The
 * compositor's thread draws between lock and unlock; events arrive on a
 * thread of this file's own and are handed to the window's handler there:
 * the handler moves them to the thread it wants. */
#ifndef RIO_FIREFOX_RIO_WINDOW_H
#define RIO_FIREFOX_RIO_WINDOW_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum rio_event_kind {
    RIO_POINTER = 1, /* x, y in the content; buttons: 1 left, 2 middle, 4 right, 8 wheel up, 16 wheel down */
    RIO_KEY,         /* keysym, down */
    RIO_CLOSE,       /* the tab's close box */
    RIO_RESIZE,      /* the desktop asks for a content of x by y (maximized, or put back) */
    RIO_LOOK,        /* light or dark changed: dark says which */
    RIO_TAB,         /* a small tab beside the window's own was pressed: x says which, RIO_TAB_NEW the "+"; y is 1 for its close box */
    RIO_PAD,         /* a game controller moved, came or went: keysym says which, down 1 while it is there, buttons its buttons
                        (and the triggers: left << 16, right << 24), x the left stick (x low 16 bits, y high), y the right
                        one the same way: the desktop's pad event as it is (protocol/pads.h) */
};

/* The small tabs a window may show beside its own (a browser's tabs), and
 * what a press of the "+" after them reports. */
/* The pointer's shapes (rio_window_pointer): the desktop's window_pointer. */
enum rio_pointer { RIO_POINTER_ARROW = 0, RIO_POINTER_TEXT = 1, RIO_POINTER_LINK = 2 };

#define RIO_TABS 8
#define RIO_TAB_NEW RIO_TABS

struct rio_event {
    enum rio_event_kind kind;
    int32_t x, y;
    uint32_t buttons;
    uint32_t keysym;
    bool down;
    bool dark;
};

struct rio_window;

typedef void (*rio_handler)(void *self, const struct rio_event *event);

/* Whether a desktop is there to open windows on. */
bool rio_available(void);

/* Whether the desktop draws dark now. */
bool rio_dark(void);

/* A window whose content is width by height, or NULL: no desktop, no
 * connection or window left, or a size the desktop will not take. */
struct rio_window *rio_window_open(int32_t width, int32_t height, const char *title, rio_handler handler, void *self);

/* A pop-up of `of` (a menu, a list, a tip): width by height with its top
 * left at x, y of `of`'s content, no tab and no frame, on top of everything.
 * NULL as rio_window_open, or when there is no room for its pixels (pop-ups
 * share what one window leaves of the connection's surface, and only a
 * process with one window open has them). It takes pointer events as a
 * window does; keys go to `of`. Closed with rio_window_close; it is not
 * resized: close it and open another. */
struct rio_window *rio_window_open_popup(struct rio_window *of, int32_t x, int32_t y, int32_t width, int32_t height,
                                         rio_handler handler, void *self);

/* The window is closed. The object stays (a drawing thread may still hold
 * it) and answers every call with "no". */
void rio_window_close(struct rio_window *w);

bool rio_window_resize(struct rio_window *w, int32_t width, int32_t height);
void rio_window_title(struct rio_window *w, const char *title);

/* Asks the desktop to give the window the whole screen (`on`), or to put
 * it back where and as large as it was. The new size arrives as the same
 * event a maximized window gets; the window draws nothing of its own around
 * the picture meanwhile. Nothing happens for a window that cannot be resized. */
void rio_window_fullscreen(struct rio_window *w, bool on);

/* Small tab `index` (0 to RIO_TABS - 1) of the window: shown with `title`,
 * `active` or not, or taken away. The desktop draws them, the active one
 * with a close box, and reports a press as RIO_TAB; the program shows the
 * tab it names, or closes it. */
void rio_window_tab(struct rio_window *w, uint32_t index, bool shown, bool active, const char *title);

/* The pointer's shape while it is over the window's content. The desktop
 * draws the pointer; a shape it has none of is the arrow. */
void rio_window_pointer(struct rio_window *w, enum rio_pointer shape);

/* The content's pixels, for drawing: false when the window is closed. Every
 * lock that says true is followed by one unlock, which tells the desktop
 * the rectangle that changed (in content coordinates). */
bool rio_window_lock(struct rio_window *w, uint8_t **data, int32_t *width, int32_t *height, int32_t *stride);
void rio_window_unlock(struct rio_window *w, int32_t x, int32_t y, int32_t width, int32_t height);

/* **Pictures the GPU draws** (docs/ui/firefox-port.md, "On the GPU").
 * After rio_use_gpu, called before the first window, every window keeps two
 * pictures in the surface; the kernel gives each as a GPU buffer, a program
 * draws the one the desktop does not show, and shows it when it is finished.
 *
 * rio_window_picture: picture `which` (0 or 1) of the window as it is now,
 * as a dma-buf descriptor the caller closes (width x height, XRGB8888 rows
 * of width pixels, the first row the top), or -1: closed, no GPU, or a
 * kernel without it. After a resize the descriptors are of the old size:
 * the caller takes them again when the size it is told differs.
 * rio_window_show: the desktop shows picture `which`, drawn at that size;
 * `changed` is the rectangle (x, y, width, height, in the content) that
 * differs from the picture shown before, a width of 0 for all of it. What
 * was drawn into a picture since it was last shown must lie within this
 * show's rectangle and the one before's. False, and nothing shown, when the
 * window has another size by now. */
void rio_use_gpu(void);

/* The pictures' fourth byte is alpha (premultiplied ARGB8888) from here on,
 * not padding: where a program leaves it 0 the window's own glass shows, as
 * around a picture kept a margin away from the window's borders. Called
 * before the first window, like rio_use_gpu. */
void rio_pictures_see_through(void);
int rio_window_picture(struct rio_window *w, int32_t which, int32_t *width, int32_t *height);

/* rio_window_show returns once the desktop has composed the picture and
 * reads the other one no more (a tenth of a second at most): the program's
 * next frame goes into that other one, and drawn sooner it would tear the
 * frame on the screen. It also paces the program to the desktop's frames.
 * A benchmark that counts frames and does not mind a torn one calls this
 * before its first window: its shows then return at once. */
void rio_shows_at_once(void);

/* The row length, in pixels, of a picture of this width: the width, or with
 * rio_use_gpu the width rounded up to the GPU's unit of two pixels. Whoever
 * imports a picture into GL gives this, times four, as its pitch. */
int32_t rio_picture_row(int32_t width);
bool rio_window_show(struct rio_window *w, int32_t which, int32_t width, int32_t height, const int32_t changed[4]);

#ifdef __cplusplus
}
#endif

#endif
