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
    uint32_t server;
    uint32_t next_handle;
    uint32_t answer_for; /* the handle whose answer arrived */
    bool answer_ok;
    struct rio_window *window[WINDOWS];
} c = {.lock = PTHREAD_MUTEX_INITIALIZER, .answered = PTHREAD_COND_INITIALIZER, .next_handle = 1};

static pthread_once_t once = PTHREAD_ONCE_INIT;
static bool connected;

static void *map_area(const char *path, size_t bytes) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (fd >= 0) {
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
    c.control = map_area(WINDOW_CONTROL_DEVICE, WINDOW_CONTROL_BYTES);
    if (c.control == NULL || c.control->magic != WINDOW_MAGIC || c.control->version != WINDOW_VERSION ||
        atomic_load(&c.control->server) == 0 || !claim_a_connection(path, sizeof path)) {
        return false;
    }
    c.surface = map_area(path, WINDOW_SURFACE_BYTES);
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

static uint32_t *pixels_of(const struct rio_window *w) {
    return c.surface + w->offset / 4u;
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

static uint32_t bytes_of(int32_t width, int32_t height) {
    uint64_t bytes = (uint64_t)width * (uint64_t)(height + TAB) * 4u;
    return (uint32_t)((bytes + PAGE - 1u) / PAGE * PAGE);
}

static bool fits(int32_t width, int32_t height) {
    return width > 0 && height > 0 && width <= WINDOW_SIDE_MAX && height + TAB <= WINDOW_SIDE_MAX &&
           bytes_of(width, height) <= WINDOW_SURFACE_BYTES;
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
                               .offset = w->offset, .stride = (uint32_t)w->width};
    struct window_request resizable = {.kind = REQ_RESIZABLE, .handle = w->handle};
    snprintf(r.title, sizeof r.title, "%s", title != NULL ? title : "Firefox");
    memset(pixels_of(w), 0, bytes_of(w->width, w->height));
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
    at = room_of(bytes_of(width, height));
    if (place < WINDOWS && at != UINT32_MAX) {
        w = c.window[place] != NULL ? c.window[place] : calloc(1, sizeof *w);
    }
    if (w != NULL) {
        *w = (struct rio_window){.handle = c.next_handle++, .width = width, .height = height, .tab = TAB,
                                 .offset = at, .bytes = bytes_of(width, height), .handler = handler, .self = self};
        c.window[place] = w;
        w = create(w, title) ? w : NULL;
    }
    pthread_mutex_unlock(&c.lock);
    return w;
}

struct rio_window *rio_window_open_popup(struct rio_window *of, int32_t x, int32_t y, int32_t width, int32_t height,
                                         rio_handler handler, void *self) {
    uint32_t bytes = (uint32_t)(((uint64_t)width * (uint64_t)height * 4u + PAGE - 1u) / PAGE * PAGE);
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
                                   .h = height, .offset = at, .stride = (uint32_t)width, .reserved = {of->handle}};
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
        uint32_t bytes = bytes_of(width, height), at = w->tab != 0 ? room_of(bytes) : UINT32_MAX; /* a pop-up is not resized */
        struct window_request r = {.kind = REQ_RESIZE, .handle = w->handle, .w = width, .h = height + TAB,
                                   .offset = at, .stride = (uint32_t)width};
        if (at != UINT32_MAX) {
            memset(c.surface + at / 4u, 0, bytes);
            ok = put(&r) && answered(w->handle);
        }
        if (ok) {
            w->offset = at, w->bytes = bytes, w->width = width, w->height = height;
        }
    } else {
        ok = w->open;
    }
    pthread_mutex_unlock(&c.lock);
    return ok;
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
    *data = (uint8_t *)(pixels_of(w) + (size_t)w->tab * (size_t)w->width);
    *width = w->width, *height = w->height, *stride = w->width * 4;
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
