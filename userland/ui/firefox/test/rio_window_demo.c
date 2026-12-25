/* SPDX-License-Identifier: MIT
 *
 * rio_window_demo — the Firefox port's window client by itself: a window
 * drawn the way Firefox's compositor will draw (lock, write, unlock), its
 * events printed, two small tabs beside its own that a press makes active
 * and the "+" adds to. `rio_window_demo [seconds]`; it ends on the close box. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "rio_window.h"

static volatile int closed, events_seen, wanted_w, wanted_h, tabs = 2, active, tabs_changed = 1;

static void on_event(void *self, const struct rio_event *e) {
    (void)self;
    events_seen++;
    printf("event %d x %d y %d buttons %u keysym %x down %d dark %d\n", (int)e->kind, e->x, e->y, e->buttons,
           e->keysym, e->down, e->dark);
    fflush(stdout);
    if (e->kind == RIO_CLOSE) {
        closed = 1;
    } else if (e->kind == RIO_RESIZE) {
        wanted_w = e->x, wanted_h = e->y;
    } else if (e->kind == RIO_TAB) { /* a small tab pressed: it becomes the active one; the "+" adds one */
        tabs += e->x == RIO_TAB_NEW && tabs < RIO_TABS ? 1 : 0;
        active = e->x == RIO_TAB_NEW ? tabs - 1 : e->x;
        tabs_changed = 1;
    }
}

/* The window's small tabs as they stand: "page 1" to "page n", one active. */
static void show_tabs(struct rio_window *w) {
    char name[16];
    for (int i = 0; i < RIO_TABS; i++) {
        snprintf(name, sizeof name, "page %d", i + 1);
        rio_window_tab(w, (uint32_t)i, i < tabs, i == active, name);
    }
    tabs_changed = 0;
}

/* A frame: a gradient that moves with `step`, opaque. */
static void draw(struct rio_window *w, uint32_t step) {
    uint8_t *data;
    int32_t width, height, stride;
    if (!rio_window_lock(w, &data, &width, &height, &stride)) {
        return;
    }
    for (int32_t y = 0; y < height; y++) {
        uint32_t *row = (uint32_t *)(data + (size_t)y * (size_t)stride);
        for (int32_t x = 0; x < width; x++) {
            row[x] = 0xff000000u | (((uint32_t)x + step) & 0xffu) << 16 | ((uint32_t)y & 0xffu) << 8 | 0x80u;
        }
    }
    rio_window_unlock(w, 0, 0, width, height);
}

int main(int argc, char **argv) {
    int seconds = argc > 1 ? atoi(argv[1]) : 10;
    struct rio_window *w = rio_window_open(480, 300, "RIO window demo", on_event, NULL);
    if (w == NULL) {
        fprintf(stderr, "rio_window_demo: no window (available %d)\n", rio_available());
        return 1;
    }
    for (int i = 0; i < seconds * 10 && !closed; i++) {
        if (wanted_w > 0) {
            printf("resize to %dx%d: %d\n", wanted_w, wanted_h, rio_window_resize(w, wanted_w, wanted_h));
            wanted_w = 0;
        }
        if (tabs_changed) {
            show_tabs(w);
        }
        draw(w, (uint32_t)i * 4u);
        usleep(100000);
    }
    rio_window_title(w, "closing");
    rio_window_close(w);
    printf("done: %d events\n", events_seen);
    return 0;
}
