/* rio-typing: Typing Tutor (Matt, 2026-12-30: a program "to learn fast
 * typing without looking"). A course of lessons from the home row
 * outwards, free practice on the learner's weak keys and two speed tests,
 * with a drawn keyboard and hands that show the finger to use.
 *
 *   rio-typing            the tutor's window
 *   rio-typing -version   the version, and nothing else
 *
 * This file is the window only: the font, the menu bar, the events handed
 * to app.h, the screen drawn by view.h, and the progress file read at the
 * start and written when something in it changed. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "keys.h"
#include "look.h"
#include "progress.h"
#include "ui.h"
#include "ui_menu.h"
#include "view.h"

#ifndef RIO_VERSION
#define RIO_VERSION "0.0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0
#endif

#define FONT_WORDS "/usr/share/fonts/inter/Inter-Medium.ttf"
#define FONT_TEXT "/usr/share/fonts/go/Go-Mono.ttf"
#define FONT_BYTES_MAX (4L << 20)
#define AID_ITEM 0

static struct ui_menu_item course_items[] = {
    {"Lessons", APP_ITEM_LESSONS, false}, {"Free practice", APP_ITEM_PRACTICE, false}, {"Speed test", APP_ITEM_TEST, false},
    {"Learner\u2026", APP_ITEM_LEARNER, false}, {NULL, 0, false}, {"Close", APP_ITEM_CLOSE, false},
};
static struct ui_menu_item view_items[] = {{"Show keyboard and hands", APP_ITEM_AID, true}};
static struct ui_menu_title titles[] = {{"Course", course_items, 6}, {"View", view_items, 1}};

static struct {
    struct ui ui;
    struct ui_window win;
    struct ui_menu menu;
    struct canvas_font words, text;
    struct art_fonts fonts;
    struct progress progress;
    struct app app;
    char path[PROGRESS_PATH_MAX];
    uint32_t buttons; /* the pointer's, at its last event */
    bool stale;       /* the window does not show what is so */
} m;

static int64_t now_ms(void) {
    struct timespec t = {0, 0};
    (void)clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* One of the system's fonts loaded from its file; its bytes stay for as long as the program runs. */
static bool load_font(struct canvas_font *font, const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    uint8_t *bytes = n > 0 && n < FONT_BYTES_MAX ? malloc((size_t)n) : NULL;
    bool ok = bytes != NULL && fseek(file, 0, SEEK_SET) == 0 && fread(bytes, 1, (size_t)n, file) == (size_t)n &&
              canvas_font_load(font, bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    if (!ok) {
        free(bytes);
    }
    return ok && canvas_font_is(font, path);
}

/* Everything under the tab: the screen, then the menu and its open list over it. */
static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, LAYOUT_W, LAYOUT_H - UI_CONTENT_TOP};
    view_items[AID_ITEM].checked = !m.progress.aid_hidden;
    do {
        ui_draw_begin(&m.ui, &m.win);
        canvas_fill(&m.win.canvas, body, UI_PAPER);
        view_draw(&m.win.canvas, &m.fonts, &m.app, now_ms());
        ui_menu_draw(&m.menu, &m.win.canvas);
    } while (!ui_draw_end(&m.ui, &m.win));
    ui_damage(&m.ui, &m.win, body);
    m.stale = false;
}

/* The pointer is the menu's first; a press it did not take is the screen's. */
static void on_pointer(const struct window_event *ev) {
    bool pressed = (ev->buttons & 1u) != 0 && (m.buttons & 1u) == 0;
    struct ui_menu_result menu = ui_menu_pointer(&m.menu, ev->x, ev->y, ev->buttons);
    m.buttons = ev->buttons;
    if (menu.chosen != 0) {
        app_item(&m.app, (enum app_item)menu.chosen);
    }
    if (menu.taken || menu.changed || menu.chosen != 0) {
        m.stale = true;
    } else if (pressed) {
        m.stale = app_press(&m.app, ev->x, ev->y, now_ms()) || m.stale;
    }
}

/* A key going down. Escape shuts an open menu first; every other key is the tutor's. */
static void on_key(const struct window_event *ev) {
    if (ev->down == 0) {
        return;
    }
    if (!ui_menu_is_open(&m.menu)) {
        m.stale = app_key(&m.app, ev->keysym, now_ms()) || m.stale;
    } else if (ev->keysym == KEY_ESCAPE) {
        ui_menu_close(&m.menu);
        m.stale = true;
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY) {
        on_key(ev);
    } else if (ev->kind == EV_LOOK) {
        m.stale = true; /* light or dark changed */
    }
}

/* The progress written when something in it changed; a failure is said once on the terminal and typing goes on. */
static void keep_the_progress(void) {
    if (app_take_unsaved(&m.app) && m.path[0] != '\0' && !progress_write(&m.progress, m.path)) {
        fprintf(stderr, "rio-typing: %s: %s\n", m.path, strerror(errno));
    }
}

/* Events are taken while they come; with none waiting the clock is looked at and the window drawn when it is stale. */
static void run(void) {
    struct window_event ev;
    while (!m.app.closing) {
        int got = ui_next_event(&m.ui, &ev, m.stale ? 0 : app_wait_ms(&m.app, now_ms()));
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        } else if (app_tick(&m.app, now_ms()) || m.stale) {
            draw();
        }
        keep_the_progress();
    }
}

/* The fonts and the connection to the desktop. False, and said, when either is not to be had. */
static bool reach_the_desktop(void) {
    if (!load_font(&m.words, FONT_WORDS) || !load_font(&m.text, FONT_TEXT)) {
        fprintf(stderr, "rio-typing: no font\n");
        return false;
    }
    m.fonts = (struct art_fonts){&m.words, &m.text};
    if (ui_connect(&m.ui) != 0) {
        fprintf(stderr, "rio-typing: %s\n", strerror(errno));
        return false;
    }
    return true;
}

/* The learners' progress from the person's file; with no file, or one that is none, everybody starts anew. */
static void read_the_progress(void) {
    const char *home = getenv("HOME");
    progress_init(&m.progress);
    if (progress_path(home != NULL ? home : "/root", m.path, sizeof m.path)) {
        (void)progress_read(&m.progress, m.path);
    }
}

static int usage(void) {
    fprintf(stderr, "Usage: rio-typing [-version]\n\n"
                    "Typing Tutor: learn to type fast without looking at the keys.\n\n"
                    "  -version  print the version and end\n");
    return 2;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "-version") == 0) {
        printf("rio-typing %s.%ld\n", RIO_VERSION, (long)RIO_BUILD);
        return 0;
    }
    if (argc != 1) {
        return usage();
    }
    if (!reach_the_desktop()) {
        return 1;
    }
    read_the_progress();
    app_init(&m.app, &m.progress, (uint32_t)now_ms() ^ (uint32_t)time(NULL));
    if (ui_window_open(&m.ui, &m.win, LAYOUT_W, LAYOUT_H, "Typing Tutor") != 0) {
        fprintf(stderr, "rio-typing: %s\n", strerror(errno));
        ui_disconnect(&m.ui);
        return 1;
    }
    ui_menu_init(&m.menu, &m.words, UI_CONTENT_TOP, titles, 2);
    draw();
    run();
    keep_the_progress();
    ui_window_close(&m.ui, &m.win);
    ui_disconnect(&m.ui);
    return 0;
}
