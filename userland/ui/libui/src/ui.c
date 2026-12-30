#include "ui.h"

#include "look.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/* The top of the surface area is the said list's (ui_draw_begin); windows' pixels end below it. */
#define SAID_AT (WINDOW_SURFACE_BYTES - WINDOW_SAID_BYTES)

#define PAGE 4096u
#define CREATE_WAIT_MS 1000

static void *map(const char *path, size_t bytes) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    int saved = errno;
    if (fd >= 0) {
        close(fd);
    }
    errno = saved;
    return p == MAP_FAILED ? NULL : p;
}

static size_t control_bytes(void) {
    return WINDOW_CONTROL_BYTES; /* the policy entry's size (window_proto.h) */
}

/* The first free connection, taken with a compare-and-swap. */
static int claim(struct ui *u) {
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        uint32_t free_state = SLOT_FREE;
        if (atomic_compare_exchange_strong(&u->control->slot[i].state, &free_state, SLOT_TAKEN)) {
            u->index = i, u->slot = &u->control->slot[i];
            u->slot->pid = (uint32_t)getpid();
            return 0;
        }
    }
    errno = EBUSY;
    return -1;
}

static int surface_of(struct ui *u) {
    char path[96];
    snprintf(path, sizeof path, "%s%u", WINDOW_SURFACE_PREFIX, u->index);
    u->surface = map(path, WINDOW_SURFACE_BYTES);
    u->says = getenv("RIO_SAY") == NULL ? 0u : strcmp(getenv("RIO_SAY"), "2") == 0 ? 2u : 1u;
    u->only_wanted = u->says == 2u;
    return u->surface != NULL ? 0 : -1;
}

int ui_connect(struct ui *u) {
    memset(u, 0, sizeof *u);
    u->control = map(WINDOW_CONTROL_DEVICE, control_bytes());
    if (u->control == NULL) {
        return -1;
    }
    if (u->control->magic != WINDOW_MAGIC || u->control->version != WINDOW_VERSION ||
        atomic_load(&u->control->server) == 0) {
        errno = ENOENT;
    } else if (claim(u) == 0 && surface_of(u) == 0) {
        u->next_handle = 1;
        u->server = atomic_load(&u->control->server);
        (void)look_take(atomic_load_explicit(&u->control->look, memory_order_relaxed)); /* the look there is, before the first thing is drawn */
        return 0;
    }
    int saved = errno;
    ui_disconnect(u);
    errno = saved;
    return -1;
}

/* The server this connected to is no more, or took the connection back: it
 * is another's now, and nothing of it may be read or written. */
static bool server_gone(const struct ui *u) {
    return atomic_load(&u->control->server) != u->server ||
           atomic_load_explicit(&u->slot->state, memory_order_acquire) != SLOT_TAKEN ||
           u->slot->pid != (uint32_t)getpid();
}

/* One request into the ring, waiting a little while it is full. Nothing is
 * written into a connection that is no longer this program's. */
static int put(struct ui *u, const struct window_request *r) {
    struct timespec ms = {0, 1000000L};
    for (int tries = 0; tries < 200 && !server_gone(u); tries++) {
        uint32_t written = atomic_load_explicit(&u->slot->requests_written, memory_order_relaxed);
        if (written - atomic_load_explicit(&u->slot->requests_read, memory_order_acquire) < WINDOW_RING) {
            u->slot->request[written % WINDOW_RING] = *r;
            atomic_store_explicit(&u->slot->requests_written, written + 1u, memory_order_release);
            atomic_fetch_add(&u->slot->request_wake, 1u);
            return 0;
        }
        nanosleep(&ms, NULL);
    }
    errno = ETIMEDOUT;
    return -1;
}

static void sleep_on(struct ui *u, uint32_t seen, int ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    (void)syscall(SYS_futex, &u->slot->event_wake, FUTEX_WAIT, seen, &t, NULL, 0); /* not private: shared */
}

int ui_next_event(struct ui *u, struct window_event *ev, int timeout_ms) {
    uint32_t seen = atomic_load(&u->slot->event_wake);
    (void)look_take(atomic_load_explicit(&u->control->look, memory_order_relaxed));
    uint32_t read = atomic_load_explicit(&u->slot->events_read, memory_order_relaxed);
    if (server_gone(u)) {
        return -1;
    }
    if (atomic_load_explicit(&u->slot->events_written, memory_order_acquire) == read) {
        sleep_on(u, seen, timeout_ms);
        if (atomic_load_explicit(&u->slot->events_written, memory_order_acquire) == read) {
            return 0;
        }
    }
    *ev = u->slot->event[read % WINDOW_RING];
    atomic_store_explicit(&u->slot->events_read, read + 1u, memory_order_release);
    (void)look_take(atomic_load_explicit(&u->control->look, memory_order_relaxed)); /* again: it may have changed while we slept, and this event says so */
    return 1;
}

/* Waits for the server's word (EV_CREATED or EV_RESIZED) on a handle,
 * keeping no other event. */
static int answered(struct ui *u, uint32_t kind, uint32_t handle) {
    struct window_event ev;
    for (int waited = 0; waited < CREATE_WAIT_MS; waited += 20) {
        int got = ui_next_event(u, &ev, 20);
        if (got < 0) {
            return -1;
        }
        if (got == 1 && ev.kind == kind && ev.handle == handle) {
            errno = ev.ok ? 0 : EINVAL;
            return ev.ok ? 0 : -1;
        }
    }
    errno = ETIMEDOUT;
    return -1;
}

/* The window's own pixels, clear, the size of what is shown (which is cleared
 * too); false with ENOMEM when there is no memory for them. */
static bool pixels_of_its_own(struct ui_window *w, uint64_t bytes) {
    memset(w->shown.px, 0, (size_t)bytes);
    w->canvas = w->shown;
    w->canvas.px = calloc(1, (size_t)bytes);
    if (w->canvas.px == NULL) {
        errno = ENOMEM;
        return false;
    }
    return true;
}

int ui_window_open(struct ui *u, struct ui_window *w, int32_t width, int32_t height, const char *title) {
    uint64_t bytes = (uint64_t)width * (uint64_t)height * 4u;
    struct window_request r = {.kind = REQ_CREATE, .handle = u->next_handle++, .w = width, .h = height,
                               .offset = u->next_offset, .stride = (uint32_t)width};
    if (width <= 0 || height <= 0 || u->next_offset + bytes > SAID_AT) {
        errno = ENOSPC;
        return -1;
    }
    snprintf(r.title, sizeof r.title, "%s", title);
    w->handle = r.handle;
    w->shown = (struct canvas){u->surface + r.offset / 4u, width, height, width};
    if (!pixels_of_its_own(w, bytes)) {
        return -1;
    }
    u->next_offset += (uint32_t)((bytes + PAGE - 1u) / PAGE * PAGE);
    u->windows++;
    return put(u, &r) == 0 ? answered(u, EV_CREATED, r.handle) : -1;
}

/* Where a resized window's pixels go: for a program's only window the half
 * of the area it is not in now (so it can be resized for ever), else fresh
 * room after everything. UINT32_MAX when it does not fit there. */
static uint32_t room_for_resize(const struct ui *u, const struct ui_window *w, uint64_t bytes) {
    uint32_t half = WINDOW_SURFACE_BYTES / 2u;
    if (u->windows == 1u && bytes <= half - WINDOW_SAID_BYTES) {
        return w->shown.px < u->surface + half / 4u ? half : 0u;
    }
    return u->next_offset + bytes <= SAID_AT ? u->next_offset : UINT32_MAX;
}

int ui_window_resize(struct ui *u, struct ui_window *w, int32_t width, int32_t height) {
    uint64_t bytes = (uint64_t)(width > 0 ? width : 0) * (uint64_t)(height > 0 ? height : 0) * 4u;
    uint32_t at = bytes != 0 ? room_for_resize(u, w, bytes) : UINT32_MAX;
    struct window_request r = {.kind = REQ_RESIZE, .handle = w->handle, .w = width, .h = height,
                               .offset = at, .stride = (uint32_t)width};
    if (at == UINT32_MAX) {
        errno = ENOSPC;
        return -1;
    }
    free(w->canvas.px);
    w->shown = (struct canvas){u->surface + at / 4u, width, height, width};
    if (!pixels_of_its_own(w, bytes)) {
        return -1;
    }
    if (at >= u->next_offset) {
        u->next_offset = at + (uint32_t)((bytes + PAGE - 1u) / PAGE * PAGE);
    }
    return put(u, &r) == 0 ? answered(u, EV_RESIZED, w->handle) : -1;
}

void ui_window_resizable(struct ui *u, const struct ui_window *w) {
    const struct window_request q = {.kind = REQ_RESIZABLE, .handle = w->handle};
    (void)put(u, &q);
}

int ui_window_fullscreen(struct ui *u, const struct ui_window *w, bool on) {
    const struct window_request q = {.kind = REQ_FULLSCREEN, .handle = w->handle, .x = on ? 1 : 0};
    return put(u, &q);
}

void ui_activate(struct ui *u, uint32_t number) {
    struct window_request q = {.kind = REQ_ACTIVATE, .x = (int32_t)number};
    (void)put(u, &q);
}

void ui_window_tab(struct ui *u, const struct ui_window *w, uint32_t index, enum window_tab_state state,
                   uint32_t colour, const char *label) {
    struct window_request q = {.kind = REQ_TAB, .handle = w->handle, .x = (int32_t)index, .y = (int32_t)state,
                               .w = (int32_t)(colour & 0xffffffu)};
    snprintf(q.title, WINDOW_TAB_LABEL, "%s", label != NULL ? label : "");
    (void)put(u, &q);
}

/* Where the list's parts lie in the surface's top: the header, the items, and
 * past room for every item the words as they are gathered. */
static struct canvas_item *said_items(const struct ui *u) {
    return (struct canvas_item *)((uint8_t *)u->surface + SAID_AT + sizeof(struct window_said));
}

/* RIO_UI_FIGURES=1: every 20 redraws, how long one took between ui_draw_begin and ui_draw_end, and in
 * which way it was made: what saying costs a program, and what saying only saves it. */
static void redraw_timed(const struct ui *u, bool begins) {
    static int asked = -1;
    static struct timespec from;
    static double spent;
    static uint32_t redraws;
    struct timespec now;
    asked = asked < 0 ? getenv("RIO_UI_FIGURES") != NULL : asked;
    if (!asked) {
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (begins) {
        from = now;
        return;
    }
    spent += (double)(now.tv_sec - from.tv_sec) * 1e3 + (double)(now.tv_nsec - from.tv_nsec) / 1e6;
    if (++redraws == 20u) {
        fprintf(stderr, "ui: 20 redraws, %.2f ms each (%s), %u items\n", spent / 20.0,
                u->says == 2u ? "said only" : u->says == 1u ? "said and drawn" : "drawn", u->said.count);
        redraws = 0, spent = 0.0;
    }
}

void ui_draw_begin(struct ui *u, struct ui_window *w) {
    struct canvas_item *items = said_items(u);
    redraw_timed(u, true);
    if (u->says == 0u) {
        return;
    }
    canvas_list_init(&u->said, items, WINDOW_SAID_ITEMS, (char *)(items + WINDOW_SAID_ITEMS),
                     SAID_AT + WINDOW_SAID_BYTES - (uint32_t)((uint8_t *)(items + WINDOW_SAID_ITEMS) - (uint8_t *)u->surface));
    canvas_saying(&u->said, &w->canvas);
    canvas_saying_only(u->says == 2u);
}

bool ui_draw_end(struct ui *u, struct ui_window *w) {
    struct window_said claimed = {u->said.count, u->said.words_used};
    struct window_request q = {.kind = REQ_SAY, .handle = w->handle, .offset = SAID_AT, .x = u->says == 2u ? 1 : 0};
    bool sound = u->said.dropped == 0 && claimed.words_bytes <= WINDOW_SAID_WORDS, drawn = u->says != 2u;
    redraw_timed(u, false);
    if (u->says == 0u) {
        return true;
    }
    canvas_saying(NULL, NULL);
    if (!sound) {
        q.offset = UINT32_MAX; /* nowhere: the server forgets what was said before */
        u->says = 1u;          /* and the pixels are drawn: by the caller's next turn if they were not */
    } else {
        memmove(u->said.items + claimed.items, u->said.words, claimed.words_bytes); /* the words follow the items said */
        memcpy((uint8_t *)u->surface + SAID_AT, &claimed, sizeof claimed);
    }
    (void)put(u, &q);
    if (drawn && u->only_wanted) {
        u->says = 2u; /* the next redraw may be one that can be said */
    }
    return sound || drawn;
}

void ui_copy_shown(struct canvas *shown, const struct canvas *drawn, struct canvas_rect r) {
    r = canvas_clip(shown, canvas_clip(drawn, r));
    for (int32_t y = r.y; y < r.y + r.h && r.w > 0; y++) {
        memcpy(shown->px + (size_t)y * (size_t)shown->stride + (size_t)r.x, drawn->px + (size_t)y * (size_t)drawn->stride + (size_t)r.x,
               (size_t)r.w * 4u);
    }
}

void ui_damage(struct ui *u, const struct ui_window *w, struct canvas_rect r) {
    const struct window_request q = {.kind = REQ_DAMAGE, .handle = w->handle, .x = r.x, .y = r.y, .w = r.w, .h = r.h};
    struct canvas shown = w->shown;
    ui_copy_shown(&shown, &w->canvas, r);
    (void)put(u, &q);
}

void ui_window_close(struct ui *u, struct ui_window *w) {
    const struct window_request q = {.kind = REQ_CLOSE, .handle = w->handle};
    (void)put(u, &q);
    free(w->canvas.px);
    w->canvas.px = NULL;
    w->handle = 0;
}

void ui_disconnect(struct ui *u) {
    if (u->slot != NULL && u->server != 0 && !server_gone(u)) {
        /* still ours: said goodbye, and the server takes the connection back */
        atomic_store_explicit(&u->slot->state, SLOT_LEAVING, memory_order_release);
        atomic_fetch_add(&u->slot->request_wake, 1u);
    }
    if (u->surface != NULL) {
        munmap(u->surface, WINDOW_SURFACE_BYTES);
    }
    if (u->control != NULL) {
        munmap(u->control, control_bytes());
    }
    memset(u, 0, sizeof *u);
}
