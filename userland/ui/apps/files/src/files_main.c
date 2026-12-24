/* rio-files — Files: a window (libui) on the disk's folders, as the concept
 * draws its Tracker: back and forward and the path on top, favourite places
 * down the left, the folder's entries as icons, a line of status at the foot.
 * A double click (or Return) opens a folder here and a file in the editor, in
 * a Terminal; BackSpace goes up; the wheel scrolls.
 *
 *   rio-files [folder] */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "look.h"
#include "canvas.h"
#include "effects.h"
#include "files.h"
#include "files_io.h"
#include "icons.h"
#include "text.h"
#include "ui.h"

#define START_WIDTH 680 /* a new window's size */
#define START_HEIGHT 450
#define WIDTH (f.win.canvas.width) /* the window as it is now: the desktop may resize it */
#define HEIGHT (f.win.canvas.height)
#define BAR_H 40
#define ARROWS_X 10 /* the bar's back, forward and up buttons start here */
#define ARROW_W 30  /* each one's width */
#define SIDE_W 150
#define FOOT_H 24
#define ROW_H 28
#define PAPER UI_PAPER
#define SIDE_TINT canvas_rgba(80, 100, 130, 20) /* a little shade over the paper */
#define INK look_ink()
#define GREY look_grey()
#define LIT canvas_rgba(60, 130, 210, 80)       /* the selection */
#define FIELD look_field(180)   /* the bar's buttons and path field */
#define DOUBLE_CLICK_S 0.5
#define WHEEL_UP 8u
#define WHEEL_DOWN 16u
#define SCROLL_STEP 42
#define TERMINAL "/usr/bin/rio-terminal"
#define EDITOR "/bin/nano"

static const struct {
    const char *name, *path;
    enum icon icon;
} places[] = {{"Root", "/", ICON_DRIVE},        {"Home", "/root", ICON_HOME},       {"Boot", "/boot", ICON_DRIVE},
              {"Volumes", "/volumes", ICON_DISKS}, {"Programs", "/usr/bin", ICON_FOLDER}, {"Temporary", "/tmp", ICON_FOLDER}};
#define PLACES (sizeof places / sizeof places[0])

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct files_list list;
    struct files_history history;
    struct files_grid grid;
    char path[FILES_PATH], status[96];
    int32_t selected;   /* -1: none */
    int32_t clicked;    /* the entry pressed last, for the double click */
    double clicked_at;
    uint32_t buttons;
} f;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (f.font_bytes = malloc((size_t)n)) != NULL &&
              fread(f.font_bytes, 1, (size_t)n, file) == (size_t)n &&
              canvas_font_load(&f.font, f.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* ── drawing ───────────────────────────────────────────────────────────── */

/* The part (x, y, w, h) of the window as a canvas of its own: what is drawn
 * into it stops at its edges. */
static struct canvas part(struct canvas_rect r) {
    struct canvas *c = &f.win.canvas;
    return (struct canvas){c->px + (size_t)r.y * (size_t)c->stride + (size_t)r.x, r.w, r.h, c->stride};
}

/* Text cut to `room` pixels, with ".." where it was cut. */
static void say_cut(struct canvas *c, int32_t x, int32_t y, float px, const char *text, int32_t room, uint32_t ink) {
    char cut[FILES_NAME + 3];
    size_t n = strlen(text) < FILES_NAME ? strlen(text) : FILES_NAME - 1u;
    memcpy(cut, text, n), cut[n] = '\0';
    while (n > 1 && canvas_text_width(&f.font, px, cut) > room) {
        n--;
        while (n > 1 && ((uint8_t)cut[n] & 0xc0u) == 0x80u) {
            n--; /* never cut inside a UTF-8 character */
        }
        memcpy(cut + n, "..", 3);
    }
    canvas_text(c, &f.font, x, y, px, cut, ink);
}

enum arrow { ARROW_BACK, ARROW_FORWARD, ARROW_UP };

/* An arrow drawn (a head and a shaft), centred on (cx, cy): back points
 * left, forward right, up up. */
static void arrow(struct canvas *c, enum arrow which, int32_t cx, int32_t cy, canvas_color ink) {
    float x = (float)cx, y = (float)cy, d = which == ARROW_BACK ? -1.0f : 1.0f;
    if (which == ARROW_UP) {
        const float head[6] = {x, y - 7.0f, x - 6.5f, y, x + 6.5f, y};
        canvas_triangle(c, head, ink);
        canvas_fill(c, (struct canvas_rect){cx - 2, cy, 4, 7}, ink);
        return;
    }
    const float head[6] = {x + 7.0f * d, y, x, y - 6.5f, x, y + 6.5f};
    canvas_triangle(c, head, ink);
    canvas_fill(c, (struct canvas_rect){which == ARROW_BACK ? cx : cx - 7, cy - 2, 7, 4}, ink);
}

/* The bar's three buttons, left to right: back, forward, up; each greyed
 * when there is nowhere to go that way. */
static void draw_arrows(struct canvas *c) {
    bool can[3] = {f.history.at > 0, f.history.at + 1u < f.history.n, strcmp(f.path, "/") != 0};
    canvas_round_rect(c, (struct canvas_rect){ARROWS_X, 7, 3 * ARROW_W, 26}, 8, FIELD);
    for (int32_t i = 0; i < 3; i++) {
        arrow(c, (enum arrow)i, ARROWS_X + i * ARROW_W + ARROW_W / 2, 20, can[i] ? INK : (look_dark() ? 0xff5c6880u : 0xffb0b8c0u));
    }
}

static void draw_bar(void) {
    int32_t field = ARROWS_X + 3 * ARROW_W + 8;
    struct canvas c = part((struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, BAR_H});
    canvas_fill(&c, (struct canvas_rect){0, 0, WIDTH, BAR_H}, PAPER);
    draw_arrows(&c);
    canvas_round_rect(&c, (struct canvas_rect){field, 7, WIDTH - field - 12, 26}, 8, FIELD);
    icon_draw(&c, ICON_FOLDER, field + 8, 10, 20);
    say_cut(&c, field + 36, 25, 15.0f, f.path, WIDTH - field - 60, INK);
    canvas_fill_over(&c, (struct canvas_rect){0, BAR_H - 1, WIDTH, 1}, 0x3013171bu);
}

static void draw_side(void) {
    struct canvas_rect r = {0, UI_CONTENT_TOP + BAR_H, SIDE_W, HEIGHT - UI_CONTENT_TOP - BAR_H - FOOT_H};
    struct canvas c = part(r);
    canvas_fill(&c, (struct canvas_rect){0, 0, r.w, r.h}, PAPER);
    canvas_fill_over(&c, (struct canvas_rect){0, 0, r.w, r.h}, SIDE_TINT);
    canvas_text(&c, &f.font, 12, 20, 12.0f, "Favorites", GREY);
    for (uint32_t i = 0; i < PLACES; i++) {
        int32_t y = 30 + (int32_t)i * ROW_H;
        if (strcmp(f.path, places[i].path) == 0) {
            canvas_round_rect(&c, (struct canvas_rect){6, y, r.w - 12, ROW_H - 2}, 7, LIT);
        }
        icon_draw(&c, places[i].icon, 12, y + 4, 18);
        canvas_text(&c, &f.font, 38, y + 18, 14.0f, places[i].name, INK);
    }
}

static void draw_entry(struct canvas *c, uint32_t i) {
    const struct files_entry *e = &f.list.e[i];
    int32_t x, y, w;
    files_cell(&f.grid, i, &x, &y);
    x -= f.grid.x, y -= f.grid.y;
    if (y + f.grid.cell_h <= 0 || y >= f.grid.h) {
        return; /* scrolled out of sight */
    }
    if ((int32_t)i == f.selected) {
        canvas_round_rect(c, (struct canvas_rect){x + 4, y + 2, f.grid.cell_w - 8, f.grid.cell_h - 4}, 9, LIT);
    }
    icon_draw(c, e->dir ? ICON_FOLDER : ICON_TEXT, x + (f.grid.cell_w - 44) / 2, y + 8, 44);
    w = canvas_text_width(&f.font, 13.0f, e->name);
    w = w > f.grid.cell_w - 12 ? f.grid.cell_w - 12 : w;
    say_cut(c, x + (f.grid.cell_w - w) / 2, y + 70, 13.0f, e->name, f.grid.cell_w - 12, INK);
}

static void draw_grid(void) {
    struct canvas_rect r = {SIDE_W, UI_CONTENT_TOP + BAR_H, WIDTH - SIDE_W, HEIGHT - UI_CONTENT_TOP - BAR_H - FOOT_H};
    struct canvas all = part(r), c = part((struct canvas_rect){f.grid.x, f.grid.y, f.grid.w, f.grid.h});
    canvas_fill(&all, (struct canvas_rect){0, 0, r.w, r.h}, PAPER);
    for (uint32_t i = 0; i < f.list.n; i++) {
        draw_entry(&c, i);
    }
    if (f.list.n == 0) {
        canvas_text(&all, &f.font, 24, 40, 14.0f, f.status[0] != '\0' ? f.status : "This folder is empty.", GREY);
    }
}

static void draw_foot(void) {
    struct canvas c = part((struct canvas_rect){0, HEIGHT - FOOT_H, WIDTH, FOOT_H});
    char text[200], size[FILES_SIZE_TEXT] = "";
    canvas_fill(&c, (struct canvas_rect){0, 0, WIDTH, FOOT_H}, PAPER);
    canvas_fill_over(&c, (struct canvas_rect){0, 0, WIDTH, 1}, 0x3013171bu);
    if (f.selected >= 0 && !f.list.e[f.selected].dir) {
        files_size_text(f.list.e[f.selected].bytes, size);
    }
    snprintf(text, sizeof text, "%u item%s%s%s%s%s", f.list.n + f.list.more, f.list.n + f.list.more == 1 ? "" : "s",
             f.list.more != 0 ? " (not all shown)" : "", size[0] != '\0' ? "   |   " : "", size,
             f.status[0] != '\0' && f.list.n != 0 ? f.status : "");
    canvas_text(&c, &f.font, 12, 16, 12.0f, text, GREY);
}

static void draw(void) {
    draw_bar();
    draw_side();
    draw_grid();
    draw_foot();
    ui_damage(&f.ui, &f.win, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP});
}

/* ── going places ──────────────────────────────────────────────────────── */

/* The folder shown; one that cannot be read leaves this one, with why. */
static void show(const char *path, bool visit) {
    static struct files_list fresh;
    if (files_read(path, &fresh) != 0) {
        snprintf(f.status, sizeof f.status, "   %.48s: %.40s", path, strerror(errno));
        return;
    }
    f.list = fresh;
    files_sort(&f.list);
    snprintf(f.path, sizeof f.path, "%s", path);
    f.status[0] = '\0', f.selected = -1, f.clicked = -1, f.grid.scroll = 0;
    if (visit) {
        files_visit(&f.history, f.path);
    }
}

/* A file opened in the editor, in a Terminal of its own; not waited for. */
static void edit(const char *path) {
    if (fork() == 0) {
        (void)setsid();
        execl(TERMINAL, TERMINAL, "-e", EDITOR, path, (char *)NULL);
        _exit(127);
    }
}

static void open_entry(int32_t i) {
    char path[FILES_PATH];
    if (i < 0 || (uint32_t)i >= f.list.n || !files_join(f.path, f.list.e[i].name, path)) {
        return;
    }
    if (f.list.e[i].dir) {
        show(path, true);
    } else {
        edit(path);
    }
}

static void go_up(void) {
    char parent[FILES_PATH];
    files_parent(f.path, parent);
    show(parent, true);
}

/* ── events ────────────────────────────────────────────────────────────── */

/* A press in the bar at window x: on an arrow, that way. */
static void press_bar(int32_t x) {
    int32_t which = x >= ARROWS_X ? (x - ARROWS_X) / ARROW_W : -1;
    const char *to = which == ARROW_BACK ? files_back(&f.history) : (which == ARROW_FORWARD ? files_forward(&f.history) : NULL);
    if (to != NULL) {
        show(to, false);
    } else if (which == ARROW_UP) {
        go_up();
    }
}

static void press_side(int32_t y) {
    int32_t row = (y - (UI_CONTENT_TOP + BAR_H) - 30) / ROW_H;
    if (y >= UI_CONTENT_TOP + BAR_H + 30 && row >= 0 && row < (int32_t)PLACES) {
        show(places[row].path, true);
    }
}

static void press_grid(int32_t x, int32_t y) {
    int32_t i = files_entry_at(&f.grid, f.list.n, x, y);
    if (i >= 0 && i == f.clicked && now() - f.clicked_at < DOUBLE_CLICK_S) {
        f.clicked = -1;
        open_entry(i);
        return;
    }
    f.selected = i, f.clicked = i, f.clicked_at = now();
}

static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~f.buttons;
    f.buttons = ev->buttons;
    if ((fresh & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        f.grid.scroll = files_scroll_clamp(&f.grid, f.list.n,
                                           f.grid.scroll + ((fresh & WHEEL_DOWN) != 0 ? SCROLL_STEP : -SCROLL_STEP));
    } else if ((fresh & 1u) == 0) {
        return; /* motion, or a release: nothing to draw */
    } else if (ev->y < UI_CONTENT_TOP + BAR_H) {
        press_bar(ev->x);
    } else if (ev->x < SIDE_W) {
        press_side(ev->y);
    } else {
        press_grid(ev->x, ev->y);
    }
    draw();
}

static void on_key(uint32_t keysym) {
    int32_t columns = files_columns(&f.grid), n = (int32_t)f.list.n, to = f.selected;
    switch (keysym) {
    case 0xff08u: go_up(); break;
    case 0xff0du: open_entry(f.selected); break;
    case 0xff51u: to = f.selected - 1; break;
    case 0xff53u: to = f.selected + 1; break;
    case 0xff52u: to = f.selected - columns; break;
    case 0xff54u: to = f.selected < 0 ? 0 : f.selected + columns; break;
    default: return;
    }
    if (to != f.selected && to >= 0 && to < n) {
        f.selected = to;
    }
    draw();
}

/* The icon grid's place for the window as it is now, scrolled to its top. */
static void lay_out(void) {
    f.grid = (struct files_grid){SIDE_W + 8, UI_CONTENT_TOP + BAR_H + 6, WIDTH - SIDE_W - 16,
                                 HEIGHT - UI_CONTENT_TOP - BAR_H - FOOT_H - 8, 100, 92, 0};
}

/* The desktop asks for a window of that size (maximized, or put back): the
 * window takes it and everything is laid out and drawn again. Sizes too
 * small to hold the bar and the side, and refused ones, change nothing. */
static void take_size(int32_t width, int32_t height) {
    if (width < SIDE_W + 220 || height < UI_CONTENT_TOP + BAR_H + FOOT_H + 120 ||
        ui_window_resize(&f.ui, &f.win, width, height) != 0) {
        return;
    }
    lay_out();
    draw();
}

static void run(void) {
    struct window_event ev;
    for (;;) {
        int got = ui_next_event(&f.ui, &ev, 1000);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1 && ev.kind == EV_POINTER) {
            on_pointer(&ev);
        } else if (got == 1 && ev.kind == EV_KEY && ev.down != 0) {
            on_key(ev.keysym);
        } else if (got == 1 && ev.kind == EV_CONFIGURE) {
            take_size(ev.x, ev.y);
        } else if (got == 1 && ev.kind == EV_LOOK) {
            draw(); /* light or dark changed */
        }
    }
}

int main(int argc, char **argv) {
    const char *start = argc > 1 ? argv[1] : "/root";
    (void)signal(SIGCHLD, SIG_IGN); /* editors started are not waited for */
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-files: no font\n");
        return 1;
    }
    if (ui_connect(&f.ui) != 0 || ui_window_open(&f.ui, &f.win, START_WIDTH, START_HEIGHT, "Files") != 0) {
        fprintf(stderr, "rio-files: %s\n", strerror(errno));
        return 1;
    }
    ui_window_resizable(&f.ui, &f.win);
    lay_out();
    show(start, true);
    if (f.history.n == 0) {
        show("/", true); /* the folder asked for could not be read */
    }
    draw();
    run();
    ui_window_close(&f.ui, &f.win);
    ui_disconnect(&f.ui);
    return 0;
}
