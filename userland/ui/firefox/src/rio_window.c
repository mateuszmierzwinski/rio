/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "rio_window.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "window_proto.h"

#define TAB 24 /* the desktop's tab: rows above the content */
#define PAGE 4096u
#define LOOK_DARK (1u << 30)
#define ANSWER_S 2
#define WINDOWS 8u

struct rio_window {
    uint32_t handle;
    int32_t width, height; /* of the content */
    uint32_t offset;       /* of its surface, the tab's rows included */
    uint32_t bytes;        /* of the surface it has from there: nobody else's while it is open */
    int32_t tab;           /* rows of the desktop's tab above the content: TAB, or 0 for a pop-up */
    int32_t shown;         /* which of its two pictures the desktop shows (0 without the GPU) */
    bool show_unanswered;  /* a picture shown that the desktop has not said it took (EV_SHOWN) */
    bool open;
    enum rio_pointer pointer; /* the shape last asked for: asked again only when it changes */
    rio_handler handler;
    void *self;
};

/* The process's one connection. Everything in it is guarded by `lock` but
 * the event ring, which only the event thread reads. */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t answered;
    struct window_control *control;
    struct window_slot *slot;
    uint32_t *surface;
    int surface_fd; /* the surface area's descriptor: the kernel gives parts of it to the GPU */
    bool gpu;       /* windows keep two pictures the GPU draws into (rio_use_gpu) */
    bool see_through; /* those pictures carry alpha (rio_pictures_see_through) */
    bool shows_at_once; /* a show does not wait for the desktop to take the picture (rio_shows_at_once) */
    uint32_t server;
    uint32_t next_handle;
    uint32_t answer_for; /* the handle whose answer arrived */
    bool answer_ok;
    struct rio_window *window[WINDOWS];
} c = {.lock = PTHREAD_MUTEX_INITIALIZER, .answered = PTHREAD_COND_INITIALIZER, .next_handle = 1};

static pthread_once_t once = PTHREAD_ONCE_INIT;
static bool connected;

/* The area mapped; its descriptor goes to `*keep` when one is asked for. */
static void *map_area(const char *path, size_t bytes, int *keep) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (keep != NULL && p != MAP_FAILED) {
        *keep = fd;
    } else if (fd >= 0) {
        close(fd);
    }
    return p == MAP_FAILED ? NULL : p;
}

static bool claim_a_connection(char *surface_path, size_t room) {
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        uint32_t free_state = SLOT_FREE;
        if (atomic_compare_exchange_strong(&c.control->slot[i].state, &free_state, SLOT_TAKEN)) {
            c.slot = &c.control->slot[i];
            c.slot->pid = (uint32_t)getpid();
            snprintf(surface_path, room, "%s%u", WINDOW_SURFACE_PREFIX, i);
            return true;
        }
    }
    return false;
}

static bool connect_to_the_desktop(void) {
    char path[96];
    c.control = map_area(WINDOW_CONTROL_DEVICE, WINDOW_CONTROL_BYTES, NULL);
    if (c.control == NULL || c.control->magic != WINDOW_MAGIC || c.control->version != WINDOW_VERSION ||
        atomic_load(&c.control->server) == 0 || !claim_a_connection(path, sizeof path)) {
        return false;
    }
    c.surface_fd = -1;
    c.surface = map_area(path, WINDOW_SURFACE_BYTES, &c.surface_fd);
    c.server = atomic_load(&c.control->server);
    return c.surface != NULL;
}

static bool alive(void) {
    return c.slot != NULL && atomic_load(&c.control->server) == c.server &&
           atomic_load(&c.slot->state) == SLOT_TAKEN && c.slot->pid == (uint32_t)getpid();
}

/* With the lock held: the one writer into the request ring. */
static bool put(const struct window_request *r) {
    struct timespec ms = {0, 1000000L};
    for (int tries = 0; tries < 200 && alive(); tries++) {
        uint32_t written = atomic_load(&c.slot->requests_written);
        if (written - atomic_load(&c.slot->requests_read) < WINDOW_RING) {
            c.slot->request[written % WINDOW_RING] = *r;
            atomic_store(&c.slot->requests_written, written + 1u);
            atomic_fetch_add(&c.slot->request_wake, 1u);
            return true;
        }
        nanosleep(&ms, NULL);
    }
    return false;
}

/* With the lock held: waits for the event thread to say what became of a
 * create or a resize of `handle`. */
static bool answered(uint32_t handle) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ANSWER_S;
    c.answer_for = 0;
    while (c.answer_for != handle) {
        if (pthread_cond_timedwait(&c.answered, &c.lock, &until) == ETIMEDOUT) {
            return false;
        }
    }
    return c.answer_ok;
}

static struct rio_window *window_of(uint32_t handle) {
    for (uint32_t i = 0; i < WINDOWS; i++) {
        if (c.window[i] != NULL && c.window[i]->open && c.window[i]->handle == handle) {
            return c.window[i];
        }
    }
    return NULL;
}

/* The GPU writes a picture's rows in units of two pixels (the PowerVR's
 * line stride; Mesa's pvr_image.c rounds a render target's width up to it).
 * A picture of an odd width drawn by the GPU therefore has rows one pixel
 * longer than its width, and read with the width as its row length it came
 * out sheared, a pixel a row: Firefox's pop-up menus did (2026-12-27). */
#define GPU_ROW_UNIT 2

int32_t rio_picture_row(int32_t width) {
    return c.gpu ? (width + GPU_ROW_UNIT - 1) / GPU_ROW_UNIT * GPU_ROW_UNIT : width;
}

static uint32_t row_bytes(int32_t width) {
    return (uint32_t)rio_picture_row(width) * 4u;
}

static uint32_t whole_pages(uint64_t bytes) {
    return (uint32_t)((bytes + PAGE - 1u) / PAGE * PAGE);
}

/* **A window's part of the surface.** Without the GPU it is one picture:
 * the tab's rows, then the content. With it there are two, so that the
 * desktop shows a finished one while the next is drawn, and each one's
 * content starts on a page: the kernel gives the GPU whole pages
 * (NAMEDAREA_IOC_GPU_PART), and the tab's rows, which nobody draws, end
 * where that page starts. */
static uint32_t block_of(int32_t width, int32_t height, int32_t tab) {
    return whole_pages((uint64_t)tab * row_bytes(width)) + whole_pages((uint64_t)row_bytes(width) * (uint64_t)height);
}

static uint32_t part_bytes(int32_t width, int32_t height, int32_t tab) {
    return c.gpu ? 2u * block_of(width, height, tab) : whole_pages((uint64_t)row_bytes(width) * (uint64_t)(height + tab));
}

/* Where the content of picture `which` lies, for a part that starts at `at`. */
static uint32_t content_at(uint32_t at, int32_t width, int32_t height, int32_t tab, int32_t which) {
    uint32_t rows = (uint32_t)tab * row_bytes(width);
    return c.gpu ? at + (uint32_t)which * block_of(width, height, tab) + whole_pages(rows) : at + rows;
}

/* The same picture as the desktop is given it: from its tab's first row. */
static uint32_t shown_at(uint32_t at, int32_t width, int32_t height, int32_t tab, int32_t which) {
    return content_at(at, width, height, tab, which) - (uint32_t)tab * row_bytes(width);
}

bool rio_dark(void) {
    return connected && (atomic_load(&c.control->look) & LOOK_DARK) != 0;
}

/* The protocol's event as ours; false for one that is not for a handler. */
static bool as_ours(const struct window_event *from, struct rio_event *to) {
    *to = (struct rio_event){.x = from->x, .y = from->y, .buttons = from->buttons, .keysym = from->keysym,
                             .down = from->down != 0, .dark = rio_dark()};
    switch (from->kind) {
    case EV_POINTER: to->kind = RIO_POINTER; return true;
    case EV_CONFIGURE: to->kind = RIO_RESIZE; return true;
    case EV_KEY: to->kind = RIO_KEY; return true;
    case EV_CLOSE: to->kind = RIO_CLOSE; return true;
    case EV_LOOK: to->kind = RIO_LOOK; return true;
    case EV_TAB: to->kind = RIO_TAB; return true;
    case EV_PAD: to->kind = RIO_PAD; return true;
    default: return false;
    }
}

/* Who an event is for, with the lock held: an answer wakes whoever asked,
 * the look goes to every window, the rest to the window named. How many. */
static uint32_t addressees(const struct window_event *e, struct rio_window **to) {
    uint32_t n = 0;
    if (e->kind == EV_CREATED || e->kind == EV_RESIZED) {
        c.answer_for = e->handle;
        c.answer_ok = e->ok != 0;
        pthread_cond_broadcast(&c.answered);
    } else if (e->kind == EV_SHOWN) {
        if (window_of(e->handle) != NULL) {
            window_of(e->handle)->show_unanswered = false;
        }
        pthread_cond_broadcast(&c.answered);
    } else if (e->kind == EV_LOOK) {
        for (uint32_t i = 0; i < WINDOWS; i++) {
            if (c.window[i] != NULL && c.window[i]->open) {
                to[n++] = c.window[i];
            }
        }
    } else if (window_of(e->handle) != NULL) {
        to[n++] = window_of(e->handle);
    }
    return n;
}

/* One event of the desktop's, handed on with no lock held. */
static void deliver(const struct window_event *e) {
    struct rio_window *to[WINDOWS];
    struct rio_event ours;
    uint32_t n;
    pthread_mutex_lock(&c.lock);
    n = addressees(e, to);
    pthread_mutex_unlock(&c.lock);
    if (!as_ours(e, &ours)) {
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        rio_handler handler = to[i]->handler;
        struct rio_event its = ours;
        if (its.kind == RIO_POINTER || its.kind == RIO_RESIZE) {
            its.y -= to[i]->tab; /* the desktop counts from the window's top, the handler from its content's */
        }
        if (handler != NULL) {
            handler(to[i]->self, &its);
        }
    }
}

static void *events(void *unused) {
    struct timespec wait = {0, 200 * 1000000L};
    (void)unused;
    while (alive()) {
        uint32_t seen = atomic_load(&c.slot->event_wake);
        uint32_t read = atomic_load(&c.slot->events_read);
        struct window_event e;
        if (atomic_load(&c.slot->events_written) == read) {
            (void)syscall(SYS_futex, &c.slot->event_wake, FUTEX_WAIT, seen, &wait, NULL, 0);
            continue;
        }
        e = c.slot->event[read % WINDOW_RING];
        atomic_store(&c.slot->events_read, read + 1u);
        deliver(&e);
    }
    return NULL;
}

static void connect_once(void) {
    pthread_t thread;
    connected = connect_to_the_desktop() && pthread_create(&thread, NULL, events, NULL) == 0;
}

bool rio_available(void) {
    pthread_once(&once, connect_once);
    return connected && alive();
}

static bool fits(int32_t width, int32_t height) {
    return width > 0 && height > 0 && width <= WINDOW_SIDE_MAX && height + TAB <= WINDOW_SIDE_MAX &&
           (uint64_t)2u * block_of(width, height, TAB) <= UINT32_MAX &&
           part_bytes(width, height, TAB) <= WINDOW_SURFACE_BYTES;
}

/* **Whose part of the surface is whose** (2026-12-26). Every open window
 * and pop-up has `bytes` from its `offset`, and what no open one has is
 * free: a window that closes gives its part back by closing, and a resize
 * takes a new part before it lets the old one go (the desktop shows the old
 * pixels until it has answered). Before, a window had one half of the
 * surface and its pop-ups or its next size the other, so a second window
 * had neither. With the lock held. */
static bool is_free(uint32_t at, uint32_t bytes) {
    for (uint32_t i = 0; i < WINDOWS; i++) {
        const struct rio_window *w = c.window[i];
        if (w != NULL && w->open && at < w->offset + w->bytes && w->offset < at + bytes) {
            return false;
        }
    }
    return (uint64_t)at + bytes <= WINDOW_SURFACE_BYTES;
}

/* The lowest free part of `bytes`: at the surface's start or right after an
 * open window's. UINT32_MAX when there is none. */
static uint32_t room_of(uint32_t bytes) {
    uint32_t best = is_free(0, bytes) ? 0u : UINT32_MAX;
    for (uint32_t i = 0; i < WINDOWS && best != 0u; i++) {
        const struct rio_window *w = c.window[i];
        uint32_t after = w != NULL && w->open ? w->offset + w->bytes : UINT32_MAX;
        if (after < best && is_free(after, bytes)) {
            best = after;
        }
    }
    return best;
}

/* A place for a window's record, with the lock held: one never used or one
 * whose window is closed; WINDOWS when all are open. */
static uint32_t free_place(void) {
    for (uint32_t i = 0; i < WINDOWS; i++) {
        if (c.window[i] == NULL || !c.window[i]->open) {
            return i;
        }
    }
    return WINDOWS;
}

/* With the lock held: the window made on the desktop. */
static bool create(struct rio_window *w, const char *title) {
    struct window_request r = {.kind = REQ_CREATE, .handle = w->handle, .w = w->width, .h = w->height + TAB,
                               .offset = shown_at(w->offset, w->width, w->height, TAB, 0),
                               .stride = (uint32_t)rio_picture_row(w->width)};
    struct window_request resizable = {.kind = REQ_RESIZABLE, .handle = w->handle};
    snprintf(r.title, sizeof r.title, "%s", title != NULL ? title : "Firefox");
    memset(c.surface + w->offset / 4u, 0, w->bytes);
    w->open = true; /* so that its answer finds it */
    w->open = put(&r) && answered(w->handle);
    return w->open && put(&resizable);
}

struct rio_window *rio_window_open(int32_t width, int32_t height, const char *title, rio_handler handler,
                                   void *self) {
    struct rio_window *w = NULL;
    uint32_t place, at;
    if (!rio_available() || !fits(width, height)) {
        return NULL;
    }
    pthread_mutex_lock(&c.lock);
    place = free_place();
    at = room_of(part_bytes(width, height, TAB));
    if (place < WINDOWS && at != UINT32_MAX) {
        w = c.window[place] != NULL ? c.window[place] : calloc(1, sizeof *w);
    }
    if (w != NULL) {
        *w = (struct rio_window){.handle = c.next_handle++, .width = width, .height = height, .tab = TAB,
                                 .offset = at, .bytes = part_bytes(width, height, TAB), .handler = handler,
                                 .self = self};
        c.window[place] = w;
        w = create(w, title) ? w : NULL;
    }
    pthread_mutex_unlock(&c.lock);
    return w;
}

struct rio_window *rio_window_open_popup(struct rio_window *of, int32_t x, int32_t y, int32_t width, int32_t height,
                                         rio_handler handler, void *self) {
    uint32_t bytes = part_bytes(width, height, 0);
    struct rio_window *w = NULL;
    uint32_t place, at;
    if (of == NULL || width <= 0 || height <= 0 || width > WINDOW_SIDE_MAX || height > WINDOW_SIDE_MAX) {
        return NULL;
    }
    pthread_mutex_lock(&c.lock);
    place = free_place();
    at = of->open && of->tab != 0 ? room_of(bytes) : UINT32_MAX; /* a pop-up has no pop-ups of its own */
    if (place < WINDOWS && at != UINT32_MAX) {
        w = c.window[place] != NULL ? c.window[place] : calloc(1, sizeof *w);
    }
    if (w != NULL) {
        struct window_request r = {.kind = REQ_POPUP, .handle = c.next_handle, .x = x, .y = y + TAB, .w = width,
                                   .h = height, .offset = shown_at(at, width, height, 0, 0),
                                   .stride = (uint32_t)rio_picture_row(width), .reserved = {of->handle}};
        *w = (struct rio_window){.handle = c.next_handle++, .width = width, .height = height, .tab = 0, .offset = at,
                                 .bytes = bytes, .handler = handler, .self = self};
        c.window[place] = w;
        memset(c.surface + at / 4u, 0, bytes);
        w->open = true; /* so that its answer finds it */
        w->open = put(&r) && answered(w->handle);
        w = w->open ? w : NULL;
    }
    pthread_mutex_unlock(&c.lock);
    return w;
}

void rio_window_close(struct rio_window *w) {
    const struct window_request r = {.kind = REQ_CLOSE, .handle = w->handle};
    pthread_mutex_lock(&c.lock);
    if (w->open) {
        (void)put(&r);
        w->open = false; /* and its part of the surface is free */
        w->handler = NULL;
    }
    pthread_mutex_unlock(&c.lock);
}

bool rio_window_resize(struct rio_window *w, int32_t width, int32_t height) {
    bool ok = false;
    if (!fits(width, height)) {
        return false;
    }
    pthread_mutex_lock(&c.lock);
    if (w->open && (width != w->width || height != w->height)) {
        uint32_t bytes = part_bytes(width, height, TAB), at = w->tab != 0 ? room_of(bytes) : UINT32_MAX; /* a pop-up is not resized */
        struct window_request r = {.kind = REQ_RESIZE, .handle = w->handle, .w = width, .h = height + TAB,
                                   .offset = at != UINT32_MAX ? shown_at(at, width, height, TAB, 0) : 0u,
                                   .stride = (uint32_t)rio_picture_row(width)};
        if (at != UINT32_MAX) {
            memset(c.surface + at / 4u, 0, bytes);
            ok = put(&r) && answered(w->handle);
        }
        if (ok) {
            w->offset = at, w->bytes = bytes, w->width = width, w->height = height, w->shown = 0;
        }
    } else {
        ok = w->open;
    }
    pthread_mutex_unlock(&c.lock);
    return ok;
}

void rio_window_fullscreen(struct rio_window *w, bool on) {
    struct window_request r = {.kind = REQ_FULLSCREEN, .handle = w->handle, .x = on ? 1 : 0};
    pthread_mutex_lock(&c.lock);
    if (w->open) {
        (void)put(&r);
    }
    pthread_mutex_unlock(&c.lock);
}

void rio_window_title(struct rio_window *w, const char *title) {
    struct window_request r = {.kind = REQ_TITLE, .handle = w->handle};
    snprintf(r.title, sizeof r.title, "%s", title != NULL ? title : "");
    pthread_mutex_lock(&c.lock);
    if (w->open) {
        (void)put(&r);
    }
    pthread_mutex_unlock(&c.lock);
}

void rio_window_tab(struct rio_window *w, uint32_t index, bool shown, bool active, const char *title) {
    struct window_request r = {.kind = REQ_TAB, .handle = w->handle, .x = (int32_t)index,
                               .y = !shown ? TAB_GONE : active ? TAB_ACTIVE : TAB_SHOWN, .h = 1 /* closable */};
    if (index >= WINDOW_TABS) {
        return;
    }
    snprintf(r.title, WINDOW_TAB_LABEL, "%s", title != NULL ? title : "");
    pthread_mutex_lock(&c.lock);
    if (w->open) {
        (void)put(&r);
    }
    pthread_mutex_unlock(&c.lock);
}

void rio_window_pointer(struct rio_window *w, enum rio_pointer shape) {
    struct window_request r = {.kind = REQ_CURSOR, .handle = w->handle, .x = (int32_t)shape};
    pthread_mutex_lock(&c.lock);
    if (w->open && w->pointer != shape) {
        w->pointer = shape;
        (void)put(&r);
    }
    pthread_mutex_unlock(&c.lock);
}

bool rio_window_lock(struct rio_window *w, uint8_t **data, int32_t *width, int32_t *height, int32_t *stride) {
    pthread_mutex_lock(&c.lock);
    if (!w->open) {
        pthread_mutex_unlock(&c.lock);
        return false;
    }
    *data = (uint8_t *)c.surface + content_at(w->offset, w->width, w->height, w->tab, w->shown);
    *width = w->width, *height = w->height, *stride = (int32_t)row_bytes(w->width);
    return true;
}

void rio_window_unlock(struct rio_window *w, int32_t x, int32_t y, int32_t width, int32_t height) {
    const struct window_request r = {.kind = REQ_DAMAGE, .handle = w->handle, .x = x, .y = y + w->tab, .w = width,
                                     .h = height};
    if (w->open && width > 0 && height > 0) {
        (void)put(&r);
    }
    pthread_mutex_unlock(&c.lock);
}

/* ── pictures the GPU draws ────────────────────────────────────────────── */

struct area_range { /* the kernel's struct namedarea_range */
    uint64_t offset, bytes;
};
#define AREA_GPU_PART 0x40104101u /* NAMEDAREA_IOC_GPU_PART */

void rio_use_gpu(void) {
    pthread_mutex_lock(&c.lock);
    c.gpu = true;
    pthread_mutex_unlock(&c.lock);
}

void rio_shows_at_once(void) {
    pthread_mutex_lock(&c.lock);
    c.shows_at_once = true;
    pthread_mutex_unlock(&c.lock);
}

#define SHOWN_WAIT_NS 100000000l /* a desktop that never answers costs a frame this long, not the program */

/* RIO_WINDOW_FIGURES=1: every 120 pictures shown, how many a second they came,
 * how long each waited for the desktop's word, and how many were never
 * answered. A program that shows fewer pictures than it draws frames is
 * found out here: the wait is in every frame's way. */
static void note_the_wait(const struct timespec *from, bool unanswered) {
    static int asked = -1;
    static uint32_t shows, lost;
    static double waited, since;
    struct timespec now;
    double t;
    asked = asked < 0 ? getenv("RIO_WINDOW_FIGURES") != NULL : asked;
    if (!asked) {
        return;
    }
    clock_gettime(CLOCK_REALTIME, &now);
    t = (double)now.tv_sec + (double)now.tv_nsec / 1e9;
    waited += t - ((double)from->tv_sec + (double)from->tv_nsec / 1e9), lost += unanswered ? 1u : 0u;
    since = shows == 0u ? t : since;
    if (++shows == 120u) {
        fprintf(stderr, "rio_window: 120 pictures shown at %.1f a second; each waited %.1f ms for the desktop, %u unanswered\n",
                120.0 / (t - since), waited * 1e3 / 120.0, lost);
        shows = lost = 0u, waited = 0.0;
    }
}

/* With the lock held: until the desktop says it has taken the picture just
 * shown (EV_SHOWN), so that the next frame is not drawn into the picture
 * it was still reading: that showed as a frame torn between two. */
static void wait_until_taken(struct rio_window *w) {
    struct timespec until, from;
    bool unanswered = false;
    clock_gettime(CLOCK_REALTIME, &until);
    from = until;
    until.tv_nsec += SHOWN_WAIT_NS;
    until.tv_sec += until.tv_nsec / 1000000000l, until.tv_nsec %= 1000000000l;
    while (w->open && w->show_unanswered) {
        if (pthread_cond_timedwait(&c.answered, &c.lock, &until) == ETIMEDOUT) {
            w->show_unanswered = false, unanswered = true;
        }
    }
    note_the_wait(&from, unanswered);
}

void rio_pictures_see_through(void) {
    pthread_mutex_lock(&c.lock);
    c.see_through = true;
    pthread_mutex_unlock(&c.lock);
}

int rio_window_picture(struct rio_window *w, int32_t which, int32_t *width, int32_t *height) {
    struct area_range part;
    int fd = -1;
    pthread_mutex_lock(&c.lock);
    if (w->open && c.gpu && c.surface_fd >= 0 && (which == 0 || which == 1)) {
        part = (struct area_range){content_at(w->offset, w->width, w->height, w->tab, which),
                                   whole_pages((uint64_t)row_bytes(w->width) * (uint64_t)w->height)};
        fd = ioctl(c.surface_fd, AREA_GPU_PART, &part);
        *width = w->width, *height = w->height;
    }
    pthread_mutex_unlock(&c.lock);
    return fd;
}

bool rio_window_show(struct rio_window *w, int32_t which, int32_t width, int32_t height, const int32_t changed[4]) {
    bool ok;
    pthread_mutex_lock(&c.lock);
    ok = w->open && c.gpu && width == w->width && height == w->height && (which == 0 || which == 1);
    if (ok) {
        const struct window_request r = {.kind = REQ_SHOW, .handle = w->handle, .x = changed[0],
                                         .y = changed[1] + w->tab, .w = width, .h = height + w->tab,
                                         .reserved = {(uint32_t)changed[2], (uint32_t)changed[3],
                                                      w->tab != 0 && !c.see_through ? 1u : 0u},
                                         .offset = shown_at(w->offset, width, height, w->tab, which),
                                         .stride = (uint32_t)rio_picture_row(width)};
        w->shown = which;
        w->show_unanswered = true;
        ok = put(&r);
        if (ok && !c.shows_at_once) {
            wait_until_taken(w);
        }
    }
    pthread_mutex_unlock(&c.lock);
    return ok;
}
