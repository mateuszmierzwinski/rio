#define _GNU_SOURCE
#include "window_ask.h"

#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

#define TRIES 50 /* a millisecond apart: a ring that stays full that long has no reader, and the request is let go */

/* One request put into the connection's ring, waiting a little for room. A
 * title or a pointer's shape that finds none is dropped: the next one says
 * it again. */
static void put(struct ui *u, const struct window_request *r) {
    struct timespec ms = {0, 1000000L};
    struct window_slot *slot = u->slot;
    for (int tries = 0; tries < TRIES; tries++) {
        uint32_t written = atomic_load_explicit(&slot->requests_written, memory_order_relaxed);
        if (written - atomic_load_explicit(&slot->requests_read, memory_order_acquire) < WINDOW_RING) {
            slot->request[written % WINDOW_RING] = *r;
            atomic_store_explicit(&slot->requests_written, written + 1u, memory_order_release);
            atomic_fetch_add(&slot->request_wake, 1u);
            return;
        }
        nanosleep(&ms, NULL);
    }
}

void window_ask_title(struct ui *u, const struct ui_window *w, const char *title) {
    struct window_request r = {.kind = REQ_TITLE, .handle = w->handle};
    snprintf(r.title, sizeof r.title, "%s", title);
    put(u, &r);
}

void window_ask_pointer(struct ui *u, const struct ui_window *w, enum window_pointer shape) {
    struct window_request r = {.kind = REQ_CURSOR, .handle = w->handle, .x = (int32_t)shape};
    put(u, &r);
}
