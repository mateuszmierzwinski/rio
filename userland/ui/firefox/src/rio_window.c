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
    uint32_t next_offset;
    uint32_t popups_used; /* bytes of the pop-ups' half handed out; back to 0 when none is open */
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

/* A window fits when it can also be resized: in half the surface area. */
static bool fits(int32_t width, int32_t height) {
    return width > 0 && height > 0 && width <= WINDOW_SIDE_MAX && height + TAB <= WINDOW_SIDE_MAX &&
           bytes_of(width, height) <= WINDOW_SURFACE_BYTES / 2u;
}

/* How many windows are open: the pop-ups, or the others. */
static uint32_t open_windows_of(bool popups) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < WINDOWS; i++) {
        n += c.window[i] != NULL && c.window[i]->open && (c.window[i]->tab == 0) == popups ? 1u : 0u;
    }
    return n;
}

static uint32_t open_windows(void) {
    return open_windows_of(false);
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
    uint32_t place;
    if (!rio_available() || !fits(width, height)) {
        return NULL;
    }
    pthread_mutex_lock(&c.lock);
    place = free_place();
    if (place < WINDOWS && c.next_offset + bytes_of(width, height) <= WINDOW_SURFACE_BYTES) {
        w = c.window[place] != NULL ? c.window[place] : calloc(1, sizeof *w);
    }
    if (w != NULL) {
        *w = (struct rio_window){.handle = c.next_handle++, .width = width, .height = height, .tab = TAB,
                                 .offset = c.next_offset, .handler = handler, .self = self};
        c.window[place] = w;
        if (create(w, title)) {
            c.next_offset += bytes_of(width, height);
        } else {
            w = NULL;
        }
    }
    pthread_mutex_unlock(&c.lock);
    return w;
}

/* **Where pop-ups' pixels go**: the half of the surface area the one open
 * window is not in, which is free until that window is resized. Handed out
 * from its start and taken back all at once when the last pop-up closes
 * (menus come and go together). UINT32_MAX without exactly one window, or
 * without room. With the lock held. */
static uint32_t room_for_a_popup(const struct rio_window *of, uint32_t bytes) {
    uint32_t half = WINDOW_SURFACE_BYTES / 2u;
    if (open_windows() != 1u || of->tab == 0 || c.popups_used + bytes > half) {
        return UINT32_MAX;
    }
    return (of->offset < half ? half : 0u) + c.popups_used;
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
    at = of->open ? room_for_a_popup(of, bytes) : UINT32_MAX;
    if (place < WINDOWS && at != UINT32_MAX) {
        w = c.window[place] != NULL ? c.window[place] : calloc(1, sizeof *w);
    }
    if (w != NULL) {
        struct window_request r = {.kind = REQ_POPUP, .handle = c.next_handle, .x = x, .y = y + TAB, .w = width,
                                   .h = height, .offset = at, .stride = (uint32_t)width, .reserved = {of->handle}};
        *w = (struct rio_window){.handle = c.next_handle++, .width = width, .height = height, .tab = 0, .offset = at,
                                 .open = true, .handler = handler, .self = self};
        c.window[place] = w;
        memset(c.surface + at / 4u, 0, bytes);
        w->open = put(&r) && answered(w->handle);
        c.popups_used += w->open ? bytes : 0u;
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
        w->open = false;
        w->handler = NULL;
        if (open_windows_of(true) == 0) {
            c.popups_used = 0; /* the last pop-up gone: their half is whole again */
        }
    }
    pthread_mutex_unlock(&c.lock);
}

/* Where a resized window's pixels go, with the lock held: for the only open
 * window the half of the area it is not in (so it can be resized for ever),
 * else fresh room after everything. UINT32_MAX when there is none. */
static uint32_t room_for(const struct rio_window *w, uint32_t bytes) {
    uint32_t half = WINDOW_SURFACE_BYTES / 2u;
    if (open_windows_of(true) != 0 || w->tab == 0) {
        return UINT32_MAX; /* the other half holds pop-ups now, and a pop-up is not resized */
    }
    if (open_windows() == 1u) {
        return w->offset < half ? half : 0u;
    }
    return c.next_offset + bytes <= WINDOW_SURFACE_BYTES ? c.next_offset : UINT32_MAX;
}

bool rio_window_resize(struct rio_window *w, int32_t width, int32_t height) {
    bool ok = false;
    if (!fits(width, height)) {
        return false;
    }
    pthread_mutex_lock(&c.lock);
    if (w->open && (width != w->width || height != w->height)) {
        uint32_t bytes = bytes_of(width, height), at = room_for(w, bytes);
        struct window_request r = {.kind = REQ_RESIZE, .handle = w->handle, .w = width, .h = height + TAB,
                                   .offset = at, .stride = (uint32_t)width};
        if (at != UINT32_MAX) {
            memset(c.surface + at / 4u, 0, bytes);
            ok = put(&r) && answered(w->handle);
        }
        if (ok) {
            w->offset = at, w->width = width, w->height = height;
            c.next_offset = at >= c.next_offset ? at + bytes : c.next_offset;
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
