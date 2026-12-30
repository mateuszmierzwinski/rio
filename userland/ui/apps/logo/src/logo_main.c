/* rio-logo: Logo, a place to learn programming by moving a turtle (Matt,
 * 2026-12-30: "to learn coding by kids, moving turtle by code, having tasks
 * there and tutorials for kids, like draw a circle, draw a square, draw a
 * house etc with tutor", and "it should support both classic and c-like").
 *
 *   rio-logo [program.logo | program.clogo]
 *   rio-logo -version
 *
 * This file is the window: the connection to the desktop, the event loop,
 * the file chooser. What the program is and does is in app.h, its picture
 * in view.h. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "chooser.h"
#include "layout.h"
#include "menus.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"
#include "view.h"
#include "window_ask.h"

#define FONT "/usr/share/fonts/inter/Inter-Medium.ttf"
#define FONT_MONO "/usr/share/fonts/go/Go-Mono.ttf"
#define FONT_BYTES_MAX (4L << 20)
#define TITLE_ROOM 64

#ifndef RIO_VERSION
#define RIO_VERSION "0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0
#endif

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font, mono;
    bool has_mono;
    struct ui_menu menu;
    struct view view;
    uint32_t buttons; /* the pointer's, at its last event */
    char title[TITLE_ROOM];
    bool closing;
} w;

static struct app app;

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* One of the system's fonts read and loaded. The bytes stay for as long as the program runs. */
static bool load_font(struct canvas_font *font, const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    uint8_t *bytes = n > 0 && n < FONT_BYTES_MAX && fseek(file, 0, SEEK_SET) == 0 ? malloc((size_t)n) : NULL;
    bool ok = bytes != NULL && fread(bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(font, bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    if (!ok) {
        free(bytes);
    }
    return ok && canvas_font_is(font, path);
}

/* The window's title made to say the program's name, when that changed. */
static void show_title(void) {
    char title[TITLE_ROOM];
    app_window_title(&app, title, sizeof title);
    if (strcmp(title, w.title) != 0) {
        snprintf(w.title, sizeof w.title, "%s", title);
        window_ask_title(&w.ui, &w.win, title);
    }
}

/* Everything under the tab drawn again and shown. */
static void draw_all(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, LAYOUT_W, LAYOUT_H - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&w.ui, &w.win);
        view_draw(&w.view, &app, &w.win.canvas);
    } while (!ui_draw_end(&w.ui, &w.win));
    ui_damage(&w.ui, &w.win, body);
    show_title();
}

/* What changed is shown: all of the window, or only the part of the field the turtle changed. With a
 * menu or a card open the field lies under it, so all is drawn. */
static void show(void) {
    bool covered = ui_menu_is_open(&w.menu) || app.card != CARD_NONE;
    if (app.stale || (covered && app.field_stale.w > 0)) {
        draw_all();
    } else if (app.field_stale.w > 0) {
        ui_damage(&w.ui, &w.win, view_draw_field(&w.view, &app, &w.win.canvas));
    }
}

/* What the app cannot do by itself: a file asked for with Files' chooser, or the window closed. */
static void carry_out(enum app_request request) {
    char folder[STORE_PATH], name[STORE_NAME_MAX + 8u], path[STORE_PATH];
    app_folder(&app, folder, sizeof folder);
    app_offered_name(&app, name, sizeof name);
    if (request == ASK_QUIT) {
        w.closing = true;
    } else if (request == ASK_OPEN && chooser_open(folder, path, sizeof path)) {
        app_open(&app, path);
    } else if (request == ASK_SAVE_AS && chooser_save(folder, name, path, sizeof path)) {
        app_save_as(&app, path);
    } else if (request == ASK_SAVE_PICTURE && chooser_save(folder, "turtle-picture.png", path, sizeof path)) {
        app_save_picture(&app, path);
    }
    app.stale = app.stale || request != ASK_NOTHING;
}

/* The pointer is the menu's first; a press it did not take is the app's. */
static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, was_down = (w.buttons & 1u) != 0;
    struct ui_menu_result m = ui_menu_pointer(&w.menu, ev->x, ev->y, ev->buttons);
    w.buttons = ev->buttons;
    if (m.chosen != 0) {
        carry_out(app_command(&app, (enum app_command)m.chosen));
    }
    if (m.taken || m.changed) {
        app.stale = true;
    } else if (down && !was_down) {
        carry_out(app_press(&app, ev->x, ev->y));
    }
}

static void on_key(const struct window_event *ev) {
    if (ui_menu_is_open(&w.menu)) {
        ui_menu_close(&w.menu);
        app.stale = true;
    } else {
        carry_out(app_key(&app, ev->keysym, ev->down != 0));
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY) {
        on_key(ev);
    } else if (ev->kind == EV_CLOSE) {
        carry_out(app_command(&app, DO_QUIT));
    } else if (ev->kind == EV_LOOK) {
        app.stale = true; /* light or dark changed */
    }
}

/* An event taken when one waits, then the run carried on by one slice, then what changed shown. The
 * turtle is shown even while events keep coming; the rest of the window when none waits. */
static void run(void) {
    struct window_event ev;
    while (!w.closing) {
        int got = ui_next_event(&w.ui, &ev, app.stale ? 0 : app_patience(&app));
        if (got < 0) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        app_tick(&app);
        if (got == 0 || app.running) {
            show();
        }
    }
}

/* The fonts, the desktop, the window, the app and its picture. False, and said, when one cannot be had. */
static bool begin(void) {
    if (!load_font(&w.font, FONT)) {
        fprintf(stderr, "rio-logo: no font\n");
        return false;
    }
    w.has_mono = load_font(&w.mono, FONT_MONO);
    if (ui_connect(&w.ui) != 0 || ui_window_open(&w.ui, &w.win, LAYOUT_W, LAYOUT_H, "Logo") != 0) {
        fprintf(stderr, "rio-logo: %s\n", strerror(errno));
        return false;
    }
    menus_begin(&w.menu, &w.font, UI_CONTENT_TOP);
    if (!app_begin(&app, getenv("HOME"), now_ms) || !view_begin(&w.view, &w.font, w.has_mono ? &w.mono : NULL, &w.menu)) {
        fprintf(stderr, "rio-logo: no memory\n");
        return false;
    }
    return true;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "-version") == 0) {
        printf("rio-logo %s.%ld\n", RIO_VERSION, (long)RIO_BUILD);
        return 0;
    }
    if (argc > 2 || (argc > 1 && argv[1][0] == '-')) {
        fprintf(stderr, "Usage: rio-logo [program.logo | program.clogo]\n       rio-logo -version\n\n"
                        "Logo: learn programming by moving a turtle.\n");
        return 2;
    }
    if (!begin()) {
        return 1;
    }
    if (argc > 1) {
        app_open(&app, argv[1]);
    }
    draw_all();
    run();
    view_end(&w.view);
    app_end(&app);
    ui_window_close(&w.ui, &w.win);
    ui_disconnect(&w.ui);
    return 0;
}
