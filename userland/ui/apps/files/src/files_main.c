/* rio-files — Files: a window (libui) on the disk's folders, as the concept
 * draws its Tracker: back and forward and the path on top, favourite places
 * down the left, the folder's entries as icons, a line of status at the foot.
 * A double click (or Return) opens a folder here and a file in the editor, in
 * a Terminal; BackSpace goes up; the wheel scrolls.
 *
 *   rio-files [folder]
 *   rio-files -choose open|save|folder [-name <name>] [folder]
 *
 * Asked to choose, it is another program's file chooser (the browser's): the
 * path chosen is its one line of output and its exit is 0; closed or Escape,
 * it prints nothing and exits 1. A file is chosen by a double click, Return
 * or the foot's button; a name to save under is typed (and BackSpace is the
 * name's then: the bar's arrow goes up). */
#define _GNU_SOURCE
#include <sys/wait.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "look.h"
#include "canvas.h"
#include "effects.h"
#include "files.h"
#include "files_io.h"
#include "icons.h"
#include "shortcut_form.h"
#include "text.h"
#include "clipboard.h"
#include "ui.h"
#include "ui_popup.h"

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

enum sheet { SHEET_NONE, SHEET_NAME, SHEET_DETAILS, SHEET_SHORTCUT };
enum naming { NAMING_A_FOLDER, NAMING_A_TEXT_FILE, NAMING_A_SHORTCUT };
/* The menu's rows. DO_COMPRESS + n packs the entry as files_compress_kind(n). */
enum action { DO_OPEN = 1, DO_COPY, DO_PASTE, DO_NEW_FOLDER, DO_NEW_TEXT, DO_DETAILS, DO_EXTRACT, DO_NEW_SHORTCUT, DO_COMPRESS };
#define SHEET_W 380
#define SHEET_BUTTON_W 100
#define SHEET_TRACK canvas_rgba(224, 228, 236, 255) /* what a field or a plain button lies on, over the sheet's white */

static const struct {
    const char *name, *path;
    enum icon icon;
} places[] = {{"Root", "/", ICON_DRIVE},        {"Home", "/root", ICON_HOME},       {"Boot", "/boot", ICON_DRIVE},
              {"Volumes", "/volumes", ICON_DISKS}, {"Programs", "/usr/bin", ICON_FOLDER}, {"Temporary", "/tmp", ICON_FOLDER},
              {"Menu", "/root/.menu", ICON_APPLICATIONS}}; /* the Menu's folder: its shortcuts are the Menu's rows */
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
    enum files_choose choose; /* asked to choose for another program, and what */
    char name[FILES_NAME];    /* the name to save under */
    bool chose;               /* the choice is printed: the program ends */
    bool gave_up;             /* Escape while choosing: it ends with nothing printed */
    pid_t archiver;           /* the archive program started from the menu, until it has ended; 0: none */
    struct ui_popup popup;    /* the right-click menu */
    struct clipboard_area *clip;
    enum sheet sheet;         /* what is asked or told over the window */
    enum naming naming;       /* SHEET_NAME: of what the name is asked */
    struct shortcut_form form; /* SHEET_SHORTCUT: the shortcut's words as they are typed */
    char new_name[FILES_NAME];
    char about[FILES_PATH];   /* SHEET_DETAILS: of what */
    struct files_details details;
    struct files_details here; /* the folder shown, and the disk it is on: the foot's */
    bool alone;                /* one sheet in a small window of its own, for the desktop's menu */
} f;

#define BUTTON_W 120 /* the foot's button, when choosing */
static const char *const choose_titles[] = {"Files", "Open a file", "Save as", "Choose a folder"};
static const char *const choose_buttons[] = {"", "Open", "Save", "Choose"};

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
    icon_draw(c, e->dir ? ICON_FOLDER : (shortcut_is(e->name) ? ICON_APP : ICON_TEXT), x + (f.grid.cell_w - 44) / 2, y + 8, 44);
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

/* A moment as the sheets and the foot write it. */
static void when_text(long long seconds, char *out, size_t room) {
    time_t t = (time_t)seconds;
    struct tm at;
    out[0] = '\0';
    if (localtime_r(&t, &at) != NULL) {
        (void)strftime(out, room, "%Y-%m-%d %H:%M", &at);
    }
}

/* The foot when choosing: what is being chosen, and the button that takes it. */
static void draw_choice(struct canvas *c) {
    char text[FILES_NAME + 40];
    if (f.choose == CHOOSE_SAVE) {
        snprintf(text, sizeof text, "Save as: %s_", f.name);
    } else {
        snprintf(text, sizeof text, "%s", f.choose == CHOOSE_OPEN ? "Choose a file to open" : "Choose this folder");
    }
    say_cut(c, 12, 16, 12.0f, text, WIDTH - BUTTON_W - 24, INK);
    canvas_fill_over(c, (struct canvas_rect){WIDTH - BUTTON_W - 4, 3, BUTTON_W, FOOT_H - 5}, LIT);
    canvas_text(c, &f.font, WIDTH - BUTTON_W + 34, 16, 12.0f, choose_buttons[f.choose], INK);
}

/* The foot (Matt, 2026-12-29): the objects shown and the one picked out with
 * its size, what the last action came to; in the middle when the folder was
 * modified; at the right the disk it is on, used and free. */
static void draw_foot(void) {
    struct canvas c = part((struct canvas_rect){0, HEIGHT - FOOT_H, WIDTH, FOOT_H});
    char text[220], count[FILES_COUNT_TEXT], size[FILES_SIZE_TEXT] = "", used[FILES_SIZE_TEXT], when[40], disk[96];
    int32_t w;
    canvas_fill(&c, (struct canvas_rect){0, 0, WIDTH, FOOT_H}, PAPER);
    canvas_fill_over(&c, (struct canvas_rect){0, 0, WIDTH, 1}, 0x3013171bu);
    if (f.choose != CHOOSE_NOTHING) {
        draw_choice(&c);
        return;
    }
    if (f.selected >= 0 && !f.list.e[f.selected].dir) {
        files_size_text(f.list.e[f.selected].bytes, size);
    }
    files_count_text(f.list.n + f.list.more, f.selected >= 0, count);
    snprintf(text, sizeof text, "%s%s%s%s%s", count, size[0] != '\0' ? " (" : "", size, size[0] != '\0' ? ")" : "",
             f.status[0] != '\0' && f.list.n != 0 ? f.status : "");
    files_size_text(f.here.disk_bytes - f.here.disk_free, used);
    files_size_text(f.here.disk_free, size);
    snprintf(disk, sizeof disk, "%s  %s used, %s free", f.here.filesystem, used, size);
    w = f.here.disk_bytes != 0 ? canvas_text_width(&f.font, 12.0f, disk) : 0;
    if (w != 0) {
        canvas_text(&c, &f.font, WIDTH - w - 12, 16, 12.0f, disk, GREY);
    }
    when_text(f.here.modified, when, sizeof when);
    snprintf(disk, sizeof disk, "Modified %s", when);
    if (when[0] != '\0' && WIDTH > 640) {
        canvas_text(&c, &f.font, (WIDTH - canvas_text_width(&f.font, 12.0f, disk)) / 2, 16, 12.0f, disk, GREY);
    }
    say_cut(&c, 12, 16, 12.0f, text, WIDTH / 2 - 100, GREY);
}

/* ── the sheets: a name asked for, details told ───────────────────────── */

static int32_t sheet_height(void) {
    return f.sheet == SHEET_NAME ? 160 : 326;
}

static struct canvas_rect sheet_rect(void) {
    int32_t h = sheet_height();
    if (f.alone) {
        return (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP};
    }
    return (struct canvas_rect){(WIDTH - SHEET_W) / 2, UI_CONTENT_TOP + (HEIGHT - UI_CONTENT_TOP - h) / 2, SHEET_W, h};
}

/* The sheet's buttons at its foot, from the right: 0 the one that does it, 1 cancel. */
static struct canvas_rect sheet_button(uint32_t i) {
    struct canvas_rect r = sheet_rect();
    return (struct canvas_rect){r.x + r.w - 16 - SHEET_BUTTON_W - (int32_t)i * (SHEET_BUTTON_W + 10), r.y + r.h - 46,
                                SHEET_BUTTON_W, 30};
}

static void draw_button(struct canvas *c, struct canvas_rect r, const char *label, bool strong) {
    int32_t w = canvas_text_width(&f.font, 13.0f, label);
    canvas_round_rect(c, r, 8, strong ? canvas_rgba(47, 111, 192, 255) : SHEET_TRACK);
    canvas_text(c, &f.font, r.x + (r.w - w) / 2, r.y + 20, 13.0f, label, strong ? canvas_rgba(255, 255, 255, 255) : INK);
}

static void draw_name_sheet(struct canvas *c, struct canvas_rect r) {
    char shown[FILES_NAME + 2];
    snprintf(shown, sizeof shown, "%s_", f.new_name);
    static const char *const titles[] = {"New folder", "New text file", "New shortcut"};
    canvas_text(c, &f.font, r.x + 18, r.y + 34, 16.0f, titles[f.naming], INK);
    canvas_round_rect(c, (struct canvas_rect){r.x + 18, r.y + 52, r.w - 36, 34}, 8, SHEET_TRACK);
    say_cut(c, r.x + 28, r.y + 74, 13.0f, shown, r.w - 56, INK);
    draw_button(c, sheet_button(0), "Create", true);
    draw_button(c, sheet_button(1), "Cancel", false);
}

/* One line of the details: what, and its value at the right. */
static void detail(struct canvas *c, struct canvas_rect r, int32_t row, const char *name, const char *value) {
    int32_t y = r.y + 70 + row * 24;
    canvas_text(c, &f.font, r.x + 18, y, 12.5f, name, GREY);
    say_cut(c, r.x + 130, y, 12.5f, value, r.w - 148, INK);
}

/* Details (Matt, 2026-12-29): name, path, type, size, size on disk, when it
 * was modified; then the disk it is on, its free space of its total. */
static void draw_details_sheet(struct canvas *c, struct canvas_rect r) {
    char size[FILES_SIZE_TEXT], other[FILES_SIZE_TEXT], when[40], disk[96];
    when_text(f.details.modified, when, sizeof when);
    canvas_text(c, &f.font, r.x + 18, r.y + 34, 16.0f, "Details", INK);
    detail(c, r, 0, "Name", files_leaf(f.about));
    detail(c, r, 1, "Path", f.about);
    detail(c, r, 2, "Type", f.details.dir ? files_type(files_leaf(f.about), true) : filekind_text(files_io_kind(f.about)));
    files_size_text(f.details.bytes, size);
    detail(c, r, 3, "Size", f.details.dir ? "-" : size);
    files_size_text(f.details.on_disk, size);
    detail(c, r, 4, "Size on disk", size);
    detail(c, r, 5, "Modified", when);
    canvas_fill_over(c, (struct canvas_rect){r.x + 18, r.y + 70 + 6 * 24 - 17, r.w - 36, 1}, canvas_rgba(128, 128, 128, 90));
    snprintf(disk, sizeof disk, "%s at %s", f.details.filesystem[0] != '\0' ? f.details.filesystem : "?", f.details.mounted_at);
    detail(c, r, 6, "Disk", disk);
    files_size_text(f.details.disk_free, size);
    files_size_text(f.details.disk_bytes, other);
    snprintf(disk, sizeof disk, "%s free of %s", size, other);
    detail(c, r, 7, "Space", f.details.disk_bytes != 0 ? disk : "-");
    draw_button(c, sheet_button(0), "OK", true);
}

/* Where field `i` of a shortcut's sheet is typed. */
static struct canvas_rect shortcut_field(uint32_t i) {
    struct canvas_rect r = sheet_rect();
    return (struct canvas_rect){r.x + 110, r.y + 56 + (int32_t)i * 50, r.w - 128 - (i == FORM_ICON ? 44 : 0), 32};
}

/* A shortcut's Details (Matt, 2026-12-30): its name, the program it starts,
 * what it gives the program, its icon; each can be typed anew and saved. */
static void draw_shortcut_sheet(struct canvas *c, struct canvas_rect r) {
    char shown[SHORTCUT_ARGUMENTS + 2];
    canvas_text(c, &f.font, r.x + 18, r.y + 34, 16.0f, "Shortcut", INK);
    say_cut(c, r.x + 110, r.y + 34, 12.0f, files_leaf(f.about), r.w - 128, GREY);
    for (uint32_t i = 0; i < FORM_FIELDS; i++) {
        struct canvas_rect at = shortcut_field(i);
        uint32_t room = 0;
        snprintf(shown, sizeof shown, "%s%s", shortcut_form_value(&f.form, i, &room), i == f.form.field ? "_" : "");
        canvas_text(c, &f.font, r.x + 18, at.y + 21, 12.5f, shortcut_form_label(i), GREY);
        canvas_round_rect(c, at, 8, i == f.form.field ? LIT : SHEET_TRACK);
        say_cut(c, at.x + 10, at.y + 21, 13.0f, shown, at.w - 20, INK);
    }
    icon_draw(c, icon_named(f.form.s.icon), r.x + r.w - 18 - 32, shortcut_field(FORM_ICON).y, 32);
    draw_button(c, sheet_button(0), "Save", shortcut_form_ready(&f.form));
    draw_button(c, sheet_button(1), "Cancel", false);
}

static void draw_sheet(void) {
    struct canvas *c = &f.win.canvas;
    struct canvas_rect r = sheet_rect();
    if (f.sheet == SHEET_NONE) {
        return;
    }
    if (!f.alone) {
        canvas_fill_over(c, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP}, canvas_rgba(0, 0, 0, 80));
    }
    canvas_round_rect(c, r, f.alone ? 0 : 12, look_field(255));
    if (f.sheet == SHEET_NAME) {
        draw_name_sheet(c, r);
    } else if (f.sheet == SHEET_SHORTCUT) {
        draw_shortcut_sheet(c, r);
    } else {
        draw_details_sheet(c, r);
    }
}

static void draw(void) {
    do {
        ui_draw_begin(&f.ui, &f.win);
        if (!f.alone) {
            draw_bar();
            draw_side();
            draw_grid();
            draw_foot();
        }
        draw_sheet();
        ui_popup_draw(&f.popup, &f.win.canvas);
    } while (!ui_draw_end(&f.ui, &f.win));
    ui_damage(&f.ui, &f.win, (struct canvas_rect){0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP});
}

/* ── going places ──────────────────────────────────────────────────────── */

/* The folder shown; one that cannot be read leaves this one, with why. */
#define VOLUMES "/volumes"

/* The disks that wait to be opened, as last read, shown under Volumes. */
static struct files_waiting waiting[FILES_WAITING];
static uint32_t waiting_count;

/* The kernel's list of disks, whole; false when it cannot be read. */
static bool read_the_disks(char *text, size_t room) {
    FILE *file = fopen("/proc/disks", "r");
    size_t n = file != NULL ? fread(text, 1, room - 1u, file) : 0;
    if (file != NULL) {
        fclose(file);
    }
    text[n] = '\0';
    return file != NULL;
}

static bool is_listed(const struct files_list *l, const char *name) {
    for (uint32_t i = 0; i < l->n; i++) {
        if (strcmp(l->e[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

/* Under Volumes: the removable disks, each as a folder: one that is open by
 * the name it is mounted under, one that is not by its label. Opening one
 * that is not mounts it (`open_a_waiting_disk`). */
static void add_the_waiting_disks(struct files_list *l) {
    static char disks[8192];
    waiting_count = read_the_disks(disks, sizeof disks) ? files_waiting_disks(disks, waiting) : 0;
    for (uint32_t i = 0; i < waiting_count && l->n < FILES_MAX; i++) {
        if (is_listed(l, waiting[i].shown)) {
            continue; /* the folder has it already */
        }
        l->e[l->n] = (struct files_entry){.dir = true};
        snprintf(l->e[l->n].name, sizeof l->e[l->n].name, "%s", waiting[i].shown);
        l->n++;
    }
}

static void show(const char *path, bool visit) {
    static struct files_list fresh;
    if (files_read(path, &fresh) != 0) {
        snprintf(f.status, sizeof f.status, "   %.48s: %.40s", path, strerror(errno));
        return;
    }
    waiting_count = 0;
    if (strcmp(path, VOLUMES) == 0) {
        add_the_waiting_disks(&fresh);
    }
    f.list = fresh;
    files_sort(&f.list);
    snprintf(f.path, sizeof f.path, "%s", path);
    f.status[0] = '\0', f.selected = -1, f.clicked = -1, f.grid.scroll = 0;
    (void)files_details_of(f.path, &f.here); /* zeroes when it cannot be told */
    if (visit) {
        files_visit(&f.history, f.path);
    }
}

#define TEXT_EDITOR "/usr/bin/rio-edit"

/* The text editor's command for `path` into argv: the desktop's own editor
 * when it is installed, else the terminal's. */
static void text_editor_argv(const char *path, const char *argv[5]) {
    if (access(TEXT_EDITOR, X_OK) == 0) {
        argv[0] = TEXT_EDITOR, argv[1] = path, argv[2] = NULL;
    } else {
        argv[0] = TERMINAL, argv[1] = "-e", argv[2] = EDITOR, argv[3] = path, argv[4] = NULL;
    }
}

/* A file opened by the program for what it holds (files_opening_of), not
 * waited for; a file nothing opens is said in the status line with its kind. */
static void edit(const char *path) {
    enum filekind kind = files_io_kind(path);
    struct files_opening how = files_opening_of(kind, files_leaf(path));
    const char *argv[5] = {how.program, path, NULL, NULL, NULL};
    if (how.how == FILES_OPEN_NOTHING) {
        snprintf(f.status, sizeof f.status, "   %.24s is a %.30s: nothing here opens it", files_leaf(path), filekind_text(kind));
        return;
    }
    if (how.how == FILES_OPEN_AS_TEXT) {
        text_editor_argv(path, argv);
    }
    if (fork() == 0) {
        (void)setsid();
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
}

/* The choice asked for is made, if there is one to make yet: its path is
 * the program's one line of output. To open, the selected file; to save,
 * the name typed; a folder, the one shown. */
static void choose(void) {
    char path[FILES_PATH];
    bool a_file = f.selected >= 0 && !f.list.e[f.selected].dir;
    const char *name = f.choose == CHOOSE_OPEN ? (a_file ? f.list.e[f.selected].name : "") : f.name;
    if (files_choice(f.choose, f.path, name, path)) {
        printf("%s\n", path);
        (void)fflush(stdout);
        f.chose = true;
    }
}

/* A file activated while choosing: to open, it is the choice; to save, its
 * name is taken as the name to save under (the button then replaces it). */
static void choose_file(int32_t i) {
    f.selected = i;
    if (f.choose == CHOOSE_OPEN) {
        choose();
    } else if (f.choose == CHOOSE_SAVE) {
        snprintf(f.name, sizeof f.name, "%s", f.list.e[i].name);
    }
}

/* A disk under Volumes that is not mounted, opened: the kernel mounts it
 * ("mount <volume>" to /proc/diskctl) and its folder is shown. True when
 * entry `i` was such a disk, whether or not it could be mounted. */
static bool open_a_waiting_disk(int32_t i) {
    static char disks[8192];
    char line[40], at[FILES_PATH];
    const struct files_waiting *w = NULL;
    FILE *ctl;
    for (uint32_t k = 0; strcmp(f.path, VOLUMES) == 0 && k < waiting_count && w == NULL; k++) {
        w = !waiting[k].mounted && strcmp(waiting[k].shown, f.list.e[i].name) == 0 ? &waiting[k] : NULL;
    }
    if (w == NULL || files_mounted_at(read_the_disks(disks, sizeof disks) ? disks : "", w->volume, at)) {
        return false; /* no such disk, or it is mounted meanwhile: a folder like any other */
    }
    ctl = fopen("/proc/diskctl", "w");
    snprintf(line, sizeof line, "mount %s\n", w->volume);
    if (ctl == NULL || fputs(line, ctl) == EOF || fclose(ctl) != 0 || !read_the_disks(disks, sizeof disks) ||
        !files_mounted_at(disks, w->volume, at)) {
        snprintf(f.status, sizeof f.status, "   %.28s could not be opened: %.40s", w->shown, strerror(errno));
        return true;
    }
    show(at, true);
    return true;
}

/* A shortcut started: its program, with its arguments, not waited for. */
static void start_shortcut(const char *path) {
    struct shortcut s;
    char parts[SHORTCUT_ARGUMENTS];
    const char *argv[SHORTCUT_ARGV + 2u];
    if (shortcut_read(path, &s) != 0 || shortcut_argv(&s, parts, argv) == 0u) {
        snprintf(f.status, sizeof f.status, "   |   %.24s: no program set", files_leaf(path));
        return;
    }
    if (fork() == 0) {
        (void)setsid();
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
}

static void open_entry(int32_t i) {
    char path[FILES_PATH];
    if (i < 0 || (uint32_t)i >= f.list.n || !files_join(f.path, f.list.e[i].name, path)) {
        return;
    }
    if (open_a_waiting_disk(i)) {
        return;
    }
    if (f.list.e[i].dir) {
        show(path, true);
    } else if (f.choose != CHOOSE_NOTHING) {
        choose_file(i);
    } else if (shortcut_is(f.list.e[i].name)) {
        start_shortcut(path);
    } else {
        edit(path);
    }
}

static void go_up(void) {
    char parent[FILES_PATH];
    files_parent(f.path, parent);
    show(parent, true);
}

/* ── what the right-click menu does ────────────────────────────────────── */

static void say_status(const char *what, const char *of, bool failed) {
    snprintf(f.status, sizeof f.status, "   |   %s %.40s%s%.30s", what, of, failed ? ": " : "", failed ? strerror(errno) : "");
}

/* The folder read again where it stands, the entry called `name` picked out. */
static void show_again(const char *name) {
    char kept[sizeof f.status], here[FILES_PATH];
    int32_t scroll = f.grid.scroll;
    snprintf(kept, sizeof kept, "%s", f.status);
    snprintf(here, sizeof here, "%s", f.path); /* `show` writes the path it is given into f.path */
    show(here, false);
    snprintf(f.status, sizeof f.status, "%s", kept);
    f.grid.scroll = files_scroll_clamp(&f.grid, f.list.n, scroll);
    for (uint32_t i = 0; name != NULL && i < f.list.n; i++) {
        if (strcmp(f.list.e[i].name, name) == 0) {
            f.selected = (int32_t)i;
        }
    }
}

/* Whether the clipboard holds a copied file or folder, and its path then. */
static bool copied(char *path) {
    static char text[FILES_CLIP];
    uint32_t changes = 0, n = f.clip != NULL ? clipboard_take(f.clip, text, sizeof text - 1u, &changes) : 0;
    text[n] = '\0';
    return files_clip_path(text, path);
}

static void copy_selected(void) {
    char path[FILES_PATH], text[FILES_CLIP];
    if (f.selected < 0 || f.clip == NULL || !files_join(f.path, f.list.e[f.selected].name, path) || !files_clip_text(path, text)) {
        return;
    }
    clipboard_put(f.clip, text, (uint32_t)strlen(text));
    say_status("Copied", f.list.e[f.selected].name, false);
}

/* What was copied, put into the folder shown under a free name. */
static void paste_here(void) {
    char from[FILES_PATH], made[FILES_NAME] = "";
    if (!copied(from)) {
        return;
    }
    if (files_copy_into(from, f.path, made) != 0) {
        say_status("Not pasted", files_leaf(from), true);
    } else {
        say_status("Pasted", made, false);
    }
    show_again(made);
}

/* The sheet that asks the new thing's name, with the first free one offered. */
static void ask_a_name(enum naming what) {
    static const char *const first[] = {"New folder", "New file.txt", "New shortcut.lnk"};
    char path[FILES_PATH];
    struct stat st;
    f.naming = what;
    for (uint32_t attempt = 0; attempt < 100u; attempt++) {
        files_free_name(first[what], attempt, f.new_name);
        if (!files_join(f.path, f.new_name, path) || lstat(path, &st) != 0) {
            break;
        }
    }
    f.sheet = SHEET_NAME;
}

/* The shortcut at f.about read into the form and its sheet put up; one
 * that says nothing yet is named after its file. */
static void edit_the_shortcut(void) {
    memset(&f.form, 0, sizeof f.form);
    (void)shortcut_read(f.about, &f.form.s);
    f.form.field = f.form.s.target[0] == '\0' ? FORM_TARGET : FORM_NAME;
    f.sheet = SHEET_SHORTCUT;
}

/* A new shortcut file called by the name asked (".lnk" after it when it has
 * none), then its sheet, for the program it is to start. */
static void create_a_shortcut(void) {
    char name[FILES_NAME];
    int rc = shortcut_form_file_name(f.new_name, name, sizeof name) ? files_make_file(f.path, name) : -1;
    say_status(rc == 0 ? "Made" : "Not made", f.new_name, rc != 0);
    f.sheet = SHEET_NONE;
    show_again(rc == 0 ? name : NULL);
    if (rc == 0 && files_join(f.path, name, f.about)) {
        edit_the_shortcut();
    }
}

static void create_named(void) {
    int rc;
    if (f.naming == NAMING_A_SHORTCUT) {
        create_a_shortcut();
        return;
    }
    rc = f.naming == NAMING_A_FOLDER ? files_make_folder(f.path, f.new_name) : files_make_file(f.path, f.new_name);
    say_status(rc == 0 ? "Made" : "Not made", f.new_name, rc != 0);
    f.sheet = SHEET_NONE;
    show_again(f.new_name);
}

/* The form written to its file. The sheet stays up when it could not be. */
static void save_the_shortcut(void) {
    if (!shortcut_form_ready(&f.form)) {
        return;
    }
    if (shortcut_write(f.about, &f.form.s) != 0) {
        say_status("Not saved", files_leaf(f.about), true);
        return;
    }
    say_status("Saved", files_leaf(f.about), false);
    f.sheet = SHEET_NONE;
    if (!f.alone) {
        show_again(files_leaf(f.about)); /* its size is another now */
    }
}

/* Details of the selected entry, or of the folder shown when none is. A
 * shortcut's are its own words, to be set. */
static void tell_details(void) {
    if (f.selected < 0 || !files_join(f.path, f.list.e[f.selected].name, f.about)) {
        snprintf(f.about, sizeof f.about, "%s", f.path);
    }
    if (files_details_of(f.about, &f.details) == 0 && !f.details.dir && shortcut_is(files_leaf(f.about))) {
        edit_the_shortcut();
    } else if (files_details_of(f.about, &f.details) == 0) {
        f.sheet = SHEET_DETAILS;
    } else {
        say_status("No details of", files_leaf(f.about), true);
    }
}

/* The archive program started on the selected entry (`how` "-extract-here",
 * or "-compress" with its `kind`), not waited for: it shows its own
 * progress. The run loop reads the folder again when it has ended. */
static void archive_selected(const char *how, const char *kind) {
    char path[FILES_PATH];
    const char *argv[5] = {FILES_ARCHIVES, how, kind != NULL ? kind : path, kind != NULL ? path : NULL, NULL};
    if (f.selected < 0 || !files_join(f.path, f.list.e[f.selected].name, path)) {
        return;
    }
    f.archiver = fork();
    if (f.archiver == 0) {
        (void)setsid();
        execv(argv[0], (char *const *)argv);
        _exit(127);
    }
}

/* The folder read again once the archive program started from here has ended. */
static void after_the_archiver(void) {
    if (f.archiver > 0 && waitpid(f.archiver, NULL, WNOHANG) != 0) {
        f.archiver = 0;
        show_again(NULL);
        draw();
    }
}

static void do_action(uint32_t action) {
    if (action >= DO_COMPRESS) {
        archive_selected("-compress", files_compress_kind(action - DO_COMPRESS));
        return;
    }
    switch (action) {
    case DO_EXTRACT: archive_selected("-extract-here", NULL); break;
    case DO_OPEN: open_entry(f.selected); break;
    case DO_COPY: copy_selected(); break;
    case DO_PASTE: paste_here(); break;
    case DO_NEW_FOLDER: ask_a_name(NAMING_A_FOLDER); break;
    case DO_NEW_TEXT: ask_a_name(NAMING_A_TEXT_FILE); break;
    case DO_NEW_SHORTCUT: ask_a_name(NAMING_A_SHORTCUT); break;
    case DO_DETAILS: tell_details(); break;
    default: break;
    }
}

static const struct ui_popup_item new_kinds[] = {{"Text file", DO_NEW_TEXT, false, NULL, 0}, {"Shortcut", DO_NEW_SHORTCUT, false, NULL, 0}};
static const struct ui_popup_item pack_kinds[FILES_COMPRESS_KINDS] = {
    {"Zip (.zip)", DO_COMPRESS + 0, false, NULL, 0},        {"7-Zip (.7z)", DO_COMPRESS + 1, false, NULL, 0},
    {"Tar, gzip (.tar.gz)", DO_COMPRESS + 2, false, NULL, 0}, {"Tar, xz (.tar.xz)", DO_COMPRESS + 3, false, NULL, 0},
    {"Tar, bzip2 (.tar.bz2)", DO_COMPRESS + 4, false, NULL, 0}, {"Tar, lzma (.tar.lzma)", DO_COMPRESS + 5, false, NULL, 0},
    {"Tar, not packed (.tar)", DO_COMPRESS + 6, false, NULL, 0}};
#define ENTRY_EXTRACT 2 /* on_entry's row that is live only on an archive */
static struct ui_popup_item on_entry[] = {{"Open", DO_OPEN, false, NULL, 0},
                                          {"Copy", DO_COPY, false, NULL, 0},
                                          {"Extract here", DO_EXTRACT, false, NULL, 0},
                                          {"Compress", 0, false, pack_kinds, FILES_COMPRESS_KINDS},
                                          {NULL, 0, false, NULL, 0},
                                          {"Details", DO_DETAILS, false, NULL, 0}};
static struct ui_popup_item on_folder[] = {{"New folder", DO_NEW_FOLDER, false, NULL, 0},
                                           {"New file", 0, false, new_kinds, 2},
                                           {"Paste", DO_PASTE, false, NULL, 0},
                                           {NULL, 0, false, NULL, 0},
                                           {"Details", DO_DETAILS, false, NULL, 0}};

/* Whether the selected entry is a file that is an archive or a packed file. */
static bool selected_is_an_archive(void) {
    char path[FILES_PATH];
    if (f.selected < 0 || f.list.e[f.selected].dir || !files_join(f.path, f.list.e[f.selected].name, path)) {
        return false;
    }
    return files_is_archive(files_io_kind(path), f.list.e[f.selected].name);
}

/* A right press in the folder: on an entry, it is picked out and its menu
 * opens; on empty space, the folder's. Paste is live only with something copied. */
static void open_popup(int32_t x, int32_t y) {
    char path[FILES_PATH];
    struct canvas_rect window = {0, UI_CONTENT_TOP, WIDTH, HEIGHT};
    f.selected = files_entry_at(&f.grid, f.list.n, x, y);
    on_folder[2].disabled = !copied(path);
    if (f.selected >= 0) {
        on_entry[ENTRY_EXTRACT].disabled = !selected_is_an_archive();
        ui_popup_open(&f.popup, &f.font, on_entry, sizeof on_entry / sizeof on_entry[0], window, x, y);
    } else {
        ui_popup_open(&f.popup, &f.font, on_folder, 5, window, x, y);
    }
}

/* A press on a shortcut's sheet: a field is the one typed into, Save writes, Cancel leaves it as it was. */
static void press_shortcut_sheet(int32_t x, int32_t y, bool on_save, bool on_cancel) {
    for (uint32_t i = 0; i < FORM_FIELDS; i++) {
        struct canvas_rect at = shortcut_field(i);
        if (x >= at.x && x < at.x + at.w && y >= at.y && y < at.y + at.h) {
            f.form.field = i;
        }
    }
    if (on_save) {
        save_the_shortcut();
    } else if (on_cancel) {
        f.sheet = SHEET_NONE;
    }
}

/* A press with a sheet up: its buttons. */
static void press_sheet(int32_t x, int32_t y) {
    struct canvas_rect ok = sheet_button(0), cancel = sheet_button(1);
    bool on_ok = x >= ok.x && x < ok.x + ok.w && y >= ok.y && y < ok.y + ok.h;
    bool on_cancel = x >= cancel.x && x < cancel.x + cancel.w && y >= cancel.y && y < cancel.y + cancel.h;
    if (f.sheet == SHEET_SHORTCUT) {
        press_shortcut_sheet(x, y, on_ok, on_cancel);
    } else if (f.sheet == SHEET_NAME && on_ok && f.new_name[0] != '\0') {
        create_named();
    } else if (on_ok || (f.sheet == SHEET_NAME && on_cancel)) {
        f.sheet = SHEET_NONE;
    }
}

/* A key with a sheet up: the name is typed, Return makes it, Escape closes. */
static void sheet_key(uint32_t keysym) {
    if (keysym == 0xff1bu || (f.sheet == SHEET_DETAILS && keysym == 0xff0du)) {
        f.sheet = SHEET_NONE;
    } else if (f.sheet == SHEET_SHORTCUT && keysym == 0xff0du) {
        save_the_shortcut();
    } else if (f.sheet == SHEET_SHORTCUT) {
        (void)shortcut_form_key(&f.form, keysym);
    } else if (f.sheet == SHEET_NAME && keysym == 0xff0du && f.new_name[0] != '\0') {
        create_named();
    } else if (f.sheet == SHEET_NAME) {
        (void)files_name_key(f.new_name, keysym);
    }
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

/* The popup's and the sheets' share of a pointer event: true when it was theirs. */
static bool popup_or_sheet(const struct window_event *ev, uint32_t fresh) {
    struct ui_popup_result r = ui_popup_pointer(&f.popup, ev->x, ev->y, ev->buttons);
    bool in_grid = ev->x >= SIDE_W && ev->y >= UI_CONTENT_TOP + BAR_H && ev->y < HEIGHT - FOOT_H;
    if (r.taken) {
        do_action(r.chosen);
        if (r.changed || r.chosen != 0) {
            draw();
        }
        return true;
    }
    if (f.sheet != SHEET_NONE) {
        if ((fresh & 1u) != 0) {
            press_sheet(ev->x, ev->y);
            f.gave_up = f.alone && f.sheet == SHEET_NONE; /* the one sheet is done with: the program ends */
            draw();
        }
        return true;
    }
    if ((fresh & 4u) != 0 && in_grid) { /* bit 2: the right button */
        open_popup(ev->x, ev->y);
        draw();
        return true;
    }
    return false;
}

static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~f.buttons;
    f.buttons = ev->buttons;
    if (popup_or_sheet(ev, fresh)) {
        return;
    }
    if ((fresh & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        f.grid.scroll = files_scroll_clamp(&f.grid, f.list.n,
                                           f.grid.scroll + ((fresh & WHEEL_DOWN) != 0 ? SCROLL_STEP : -SCROLL_STEP));
    } else if ((fresh & 1u) == 0) {
        return; /* motion, or a release: nothing to draw */
    } else if (ev->y >= HEIGHT - FOOT_H) {
        if (f.choose != CHOOSE_NOTHING && ev->x >= WIDTH - BUTTON_W - 4) {
            choose();
        }
    } else if (ev->y < UI_CONTENT_TOP + BAR_H) {
        press_bar(ev->x);
    } else if (ev->x < SIDE_W) {
        press_side(ev->y);
    } else {
        press_grid(ev->x, ev->y);
    }
    draw();
}

/* Return: into the selected folder; else, when choosing, the choice; else
 * the selected file is opened. */
static void on_return(void) {
    bool a_folder = f.selected >= 0 && f.list.e[f.selected].dir;
    if (f.choose != CHOOSE_NOTHING && !a_folder) {
        choose();
    } else {
        open_entry(f.selected);
    }
}

/* A key that is the chooser's own: Escape gives up, and what is typed is
 * the name to save under. */
static bool chooser_key(uint32_t keysym) {
    if (f.choose != CHOOSE_NOTHING && keysym == 0xff1bu) {
        f.gave_up = true;
        return true;
    }
    return f.choose == CHOOSE_SAVE && files_name_key(f.name, keysym);
}

static void on_key(uint32_t keysym) {
    int32_t columns = files_columns(&f.grid), n = (int32_t)f.list.n, to = f.selected;
    if (f.sheet != SHEET_NONE) {
        sheet_key(keysym);
        f.gave_up = f.alone && f.sheet == SHEET_NONE;
        draw();
        return;
    }
    if (chooser_key(keysym)) {
        draw();
        return;
    }
    switch (keysym) {
    case 0xff08u: go_up(); break;
    case 0xff0du: on_return(); break;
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
    if (f.alone || width < SIDE_W + 220 || height < UI_CONTENT_TOP + BAR_H + FOOT_H + 120 ||
        ui_window_resize(&f.ui, &f.win, width, height) != 0) {
        return;
    }
    lay_out();
    draw();
}

static void run(void) {
    struct window_event ev;
    while (!f.chose && !f.gave_up) {
        int got = ui_next_event(&f.ui, &ev, 1000);
        after_the_archiver();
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

/* The command line: `-choose <mode>` and `-name <name>` in any order, and
 * the folder to start in, which is returned ("/root" when none is named). */
static const char *arguments(int argc, char **argv) {
    const char *start = "/root";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-choose") == 0 && i + 1 < argc) {
            f.choose = files_choose_of(argv[++i]);
        } else if (strcmp(argv[i], "-name") == 0 && i + 1 < argc) {
            snprintf(f.name, sizeof f.name, "%s", argv[++i]);
        } else {
            start = argv[i];
        }
    }
    return start;
}

/* What the desktop's menu asks of Files with no window at all: `-copy
 * <path>` puts the path on the clipboard, `-paste <folder>` puts what is
 * there into the folder. The exit status, or -1 when argv asks neither. */
static int without_a_window(int argc, char **argv) {
    char text[FILES_CLIP], made[FILES_NAME];
    if (argc != 3 || (strcmp(argv[1], "-copy") != 0 && strcmp(argv[1], "-paste") != 0)) {
        return -1;
    }
    f.clip = clipboard_open();
    if (f.clip == NULL) {
        return 1;
    }
    if (strcmp(argv[1], "-copy") == 0) {
        if (!files_clip_text(argv[2], text)) {
            return 1;
        }
        clipboard_put(f.clip, text, (uint32_t)strlen(text));
        return 0;
    }
    return copied(text) && files_copy_into(text, argv[2], made) == 0 ? 0 : 1;
}

/* One sheet in a small window of its own: `-new folder|text <folder>` asks
 * the name and makes it there (`-new shortcut` then asks what it starts),
 * `-details <path>` tells of it. False when
 * argv asks neither, or there is nothing to tell. */
static bool a_sheet_alone(int argc, char **argv) {
    bool naming = argc == 4 && strcmp(argv[1], "-new") == 0, telling = argc == 3 && strcmp(argv[1], "-details") == 0;
    if (!naming && !telling) {
        return false;
    }
    f.alone = true;
    f.selected = -1;
    snprintf(f.path, sizeof f.path, "%s", naming ? argv[3] : argv[2]);
    if (naming) {
        ask_a_name(strcmp(argv[2], "folder") == 0 ? NAMING_A_FOLDER : (strcmp(argv[2], "shortcut") == 0 ? NAMING_A_SHORTCUT : NAMING_A_TEXT_FILE));
    } else {
        tell_details();
    }
    return f.sheet != SHEET_NONE;
}

/* The program as one sheet: its small window, until the sheet is done with. */
static int run_alone(void) {
    static const char *const titles[] = {"Files", "Files: New", "Files: Details", "Files: Shortcut"};
    int32_t tall = f.sheet == SHEET_NAME && f.naming != NAMING_A_SHORTCUT ? 160 : 326; /* a new shortcut's own sheet comes after its name's */
    if (ui_connect(&f.ui) != 0 || ui_window_open(&f.ui, &f.win, SHEET_W, tall + UI_CONTENT_TOP, titles[f.sheet]) != 0) {
        fprintf(stderr, "rio-files: %s\n", strerror(errno));
        return 1;
    }
    ui_popup_close(&f.popup);
    draw();
    run();
    ui_window_close(&f.ui, &f.win);
    ui_disconnect(&f.ui);
    return 0;
}

int main(int argc, char **argv) {
    int done = without_a_window(argc, argv);
    const char *start;
    bool asked;
    if (done >= 0) {
        return done;
    }
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf") ||
        !canvas_font_is(&f.font, "/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-files: no font\n");
        return 1;
    }
    if (a_sheet_alone(argc, argv)) {
        return run_alone();
    }
    f.alone = false;
    start = arguments(argc, argv);
    asked = f.choose != CHOOSE_NOTHING;
    (void)signal(SIGCHLD, SIG_IGN); /* editors started are not waited for */
    if (ui_connect(&f.ui) != 0 || ui_window_open(&f.ui, &f.win, START_WIDTH, START_HEIGHT, choose_titles[f.choose]) != 0) {
        fprintf(stderr, "rio-files: %s\n", strerror(errno));
        return 1;
    }
    ui_window_resizable(&f.ui, &f.win);
    f.clip = clipboard_open(); /* none: Copy and Paste do nothing */
    ui_popup_close(&f.popup);
    lay_out();
    show(start, true);
    if (f.history.n == 0) {
        show("/", true); /* the folder asked for could not be read */
    }
    draw();
    /* RIO_FILES_REDRAWS=n: the window drawn n more times at once, for timing a redraw (with RIO_UI_FIGURES). */
    for (int n = getenv("RIO_FILES_REDRAWS") != NULL ? atoi(getenv("RIO_FILES_REDRAWS")) : 0; n > 0; n--) {
        draw();
    }
    run();
    ui_window_close(&f.ui, &f.win);
    ui_disconnect(&f.ui);
    return asked && !f.chose ? 1 : 0;
}
