/* rio-pictures — Pictures, the image viewer (plan E5.6: "pictures opened
 * from the file manager, stepped through, zoomed").
 *
 * The picture named is shown fitted to the window; the other pictures of its
 * folder (PNG and JPEG: what canvas's picture_load decodes) are stepped
 * through in the order of their names. It is zoomed in steps from 25% to
 * 800% and, larger than the window, dragged about, never past its edges.
 * Everything worked out for that is view.c's, which has no window.
 *
 *   rio-pictures [file]
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "canvas.h"
#include "effects.h"
#include "look.h"
#include "picture.h"
#include "print.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"
#include "view.h"

#define START_W 800
#define START_H 600
#define LEAST_W 420 /* the strip's buttons, a name and the status still fit */
#define LEAST_H 300
#define PAD 10
#define STRIP_H 40
#define BUTTON_W 76
#define BUTTON_H 26
#define TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* under the title bar and the menu bar */
#define WHEEL_UP 8u /* the pointer's wheel, as buttons 4 and 5 */
#define WHEEL_DOWN 16u
#define LIST_ROOM 4096u /* a folder's pictures at most: 1 MiB of names */
#define DIR_ROOM 1024u

enum button { PREVIOUS, NEXT, BUTTONS };

/* What can be asked for, by a menu's item, a key or a button alike. */
enum { ID_CLOSE = 1, ID_PRINT, ID_ZOOM_IN, ID_ZOOM_OUT, ID_FIT, ID_ACTUAL, ID_PREVIOUS, ID_NEXT, ID_FIRST, ID_LAST };

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct view_list list;  /* the folder's pictures, and which one shows */
    char dir[DIR_ROOM];     /* the folder they are in */
    struct canvas picture;  /* the one decoded; px NULL when none shows */
    struct view view;
    char note[128];         /* said in the middle of the window when no picture shows */
    char said[PRINT_SAID];  /* what came of File, Print: shown under the picture until something else is asked for */
    uint32_t buttons;       /* the pointer's, at the last event */
    bool dragging;          /* the picture is held by the pointer */
    int32_t held_x, held_y; /* where the pointer held it last */
    bool stale;             /* what the window shows is no longer what there is */
    bool closing;           /* File, Close was chosen */
} s;

static const char *const labels[BUTTONS] = {"Previous", "Next"};
static const uint32_t button_ids[BUTTONS] = {ID_PREVIOUS, ID_NEXT};

static struct ui_menu_item file_items[] = {{"Print", ID_PRINT, false}, {NULL, 0, false}, {"Close", ID_CLOSE, false}};
static struct ui_menu_item view_items[] = {{"Zoom in  (+)", ID_ZOOM_IN, false},   {"Zoom out  (-)", ID_ZOOM_OUT, false},
                                           {"Fit  (0)", ID_FIT, true},            {"Actual size  (1)", ID_ACTUAL, false},
                                           {NULL, 0, false},                      {"Previous  (Left)", ID_PREVIOUS, false},
                                           {"Next  (Right)", ID_NEXT, false}};
#define FIT_ITEM 2u
static struct ui_menu_title titles[] = {{"File", file_items, 3}, {"View", view_items, 7}};

/* The keys, each with what it asks for (X keysyms, as the desktop sends them). */
static const struct {
    uint32_t keysym, id;
} keys[] = {{0xff51u, ID_PREVIOUS}, {0xff53u, ID_NEXT},     {0xff55u, ID_PREVIOUS}, {0xff56u, ID_NEXT}, /* Left, Right, Page Up, Page Down */
            {0xff50u, ID_FIRST},    {0xff57u, ID_LAST},                                                 /* Home, End */
            {'+', ID_ZOOM_IN},      {'=', ID_ZOOM_IN},      {0xffabu, ID_ZOOM_IN},                      /* = is + unshifted; the keypad's + */
            {'-', ID_ZOOM_OUT},     {0xffadu, ID_ZOOM_OUT}, {'0', ID_FIT},          {0xffb0u, ID_FIT},
            {'1', ID_ACTUAL},       {0xffb1u, ID_ACTUAL}};

/* ── the folder and the picture ────────────────────────────────────────── */

/* The names of the folder's pictures into the list, in whatever order the folder gives them. */
static void read_the_folder(void) {
    DIR *folder = opendir(s.dir);
    const struct dirent *entry;
    while (folder != NULL && (entry = readdir(folder)) != NULL) {
        (void)view_list_add(&s.list, entry->d_name);
    }
    if (folder != NULL) {
        closedir(folder);
    }
}

/* The list's picture decoded and fitted. One that will not decode leaves
 * no picture and says so in the window; so does an empty list. */
static void show_the_picture(void) {
    char path[DIR_ROOM + VIEW_NAME + 2u];
    const char *name = s.list.name[s.list.at];
    free(s.picture.px);
    s.picture = (struct canvas){0};
    s.view = view_of(0, 0);
    s.dragging = false, s.stale = true;
    if (s.list.count == 0) {
        snprintf(s.note, sizeof s.note, "No picture is open.");
        return;
    }
    snprintf(path, sizeof path, "%s/%s", s.dir, name);
    if (picture_load(path, &s.picture) != 0) {
        s.picture = (struct canvas){0};
        snprintf(s.note, sizeof s.note, "%.100s cannot be shown.", name);
        return;
    }
    s.note[0] = '\0';
    s.view = view_of(s.picture.width, s.picture.height);
}

/* The file at `path` shown, its folder's pictures the list; nothing for no path or one with no file's name. */
static void open_a_path(const char *path) {
    const char *name = "";
    s.list.count = 0, s.list.at = 0;
    if (path != NULL && view_split_path(path, s.dir, sizeof s.dir, &name)) {
        read_the_folder();
        view_list_settle(&s.list, name);
    }
    show_the_picture();
}

/* ── the window ────────────────────────────────────────────────────────── */

/* Where the picture is looked at: between the menu bar and the strip. */
static struct canvas_rect picture_space(void) {
    return (struct canvas_rect){0, TOP, s.win.canvas.width, s.win.canvas.height - TOP - STRIP_H};
}

static struct canvas_rect strip_box(void) {
    return (struct canvas_rect){0, s.win.canvas.height - STRIP_H, s.win.canvas.width, STRIP_H};
}

static struct canvas_rect button_box(enum button b) {
    return (struct canvas_rect){PAD + (int32_t)b * (BUTTON_W + 6), strip_box().y + (STRIP_H - BUTTON_H) / 2, BUTTON_W, BUTTON_H};
}

/* The picture at its zoom and place, cut to its space: the space is given
 * to the scaling as a canvas of its own, which clips to it. */
static void draw_the_picture(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect space = picture_space(), to = view_drawn(&s.view, space);
    struct canvas part = {c->px + (size_t)space.y * (size_t)c->stride + (size_t)space.x, space.w, space.h, c->stride};
    if (s.picture.px == NULL || space.w <= 0 || space.h <= 0) {
        return;
    }
    to.x -= space.x, to.y -= space.y;
    canvas_scale(&part, to, &s.picture, (struct canvas_rect){0, 0, s.picture.width, s.picture.height});
}

/* A line of words in the middle of the picture's space, `down` rows under its middle. */
static void draw_in_the_middle(const char *words, int32_t down, float px, canvas_color colour) {
    struct canvas_rect space = picture_space();
    int32_t x = space.x + (space.w - canvas_text_width(&s.font, px, words)) / 2;
    (void)canvas_text(&s.win.canvas, &s.font, x, space.y + space.h / 2 + down, px, words, colour);
}

/* What came of printing, on a plate at the foot of the picture's space. */
static void draw_what_printing_said(void) {
    struct canvas_rect space = picture_space();
    int32_t wide = canvas_text_width(&s.font, 13.0f, s.said) + 24;
    struct canvas_rect plate = {space.x + (space.w - wide) / 2, space.y + space.h - 40, wide, 28};
    if (s.said[0] == '\0') {
        return;
    }
    canvas_round_rect(&s.win.canvas, plate, 8, canvas_rgba(20, 24, 36, 220));
    (void)canvas_text(&s.win.canvas, &s.font, plate.x + 12, plate.y + 19, 13.0f, s.said, canvas_rgba(255, 255, 255, 255));
}

/* What is said when no picture shows; under it, for a file that is there, why it may not have decoded. */
static void draw_the_note(void) {
    if (s.picture.px != NULL) {
        return;
    }
    draw_in_the_middle(s.note, 0, 15.0f, look_ink());
    if (s.list.count != 0) {
        draw_in_the_middle("Not a PNG or JPEG picture, damaged, or larger than 8192 pixels a side or 16 megapixels.", 24, 12.0f,
                           look_grey());
    }
}

/* A button of the strip; one that would do nothing (the list's end) is drawn faint. */
static void draw_button(enum button b) {
    struct canvas_rect box = button_box(b);
    bool leads = view_step(s.list.at, s.list.count, b == PREVIOUS ? VIEW_PREVIOUS : VIEW_NEXT) != s.list.at;
    canvas_round_rect(&s.win.canvas, box, 8, look_field(leads ? 200 : 90));
    (void)canvas_text(&s.win.canvas, &s.font, box.x + (box.w - canvas_text_width(&s.font, 13.0f, labels[b])) / 2, box.y + 18, 13.0f,
                      labels[b], leads ? look_ink() : look_grey());
}

/* The strip at the foot: the buttons, the file's name, and at the right its
 * size, zoom and place. A long name is cut where the status begins. */
static void draw_the_strip(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect strip = strip_box();
    char status[VIEW_STATUS];
    int32_t status_x, base = strip.y + STRIP_H / 2 + 5;
    struct canvas name_room = *c;
    view_status(&s.view, picture_space(), s.list.at, s.list.count, status);
    status_x = strip.w - PAD - canvas_text_width(&s.font, 13.0f, status);
    name_room.width = status_x - PAD > 0 ? status_x - PAD : 0;
    for (int b = PREVIOUS; b < BUTTONS; b++) {
        draw_button((enum button)b);
    }
    if (s.list.count != 0) {
        (void)canvas_text(&name_room, &s.font, button_box(NEXT).x + BUTTON_W + PAD, base, 13.0f, s.list.name[s.list.at], look_ink());
    }
    (void)canvas_text(c, &s.font, status_x, base, 13.0f, status, look_grey());
}

/* All of the window under its tab, drawn in the program's own pixels and
 * shown in one pass; the menu last, its open list over the picture. */
static void draw_everything(void) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect all = {0, UI_CONTENT_TOP, c->width, c->height - UI_CONTENT_TOP};
    view_items[FIT_ITEM].checked = s.view.zoom == VIEW_ZOOM_FIT;
    canvas_fill(c, all, UI_PAPER);
    draw_the_picture();
    draw_the_note();
    draw_what_printing_said();
    draw_the_strip();
    ui_menu_draw(&s.menu, c);
    ui_damage(&s.ui, &s.win, all);
    s.stale = false;
}

/* ── what is asked for ─────────────────────────────────────────────────── */

/* Another picture of the list shown; at the list's end nothing happens. */
static void step_to(enum view_move move) {
    uint32_t to = view_step(s.list.at, s.list.count, move);
    if (to != s.list.at) {
        s.list.at = to;
        show_the_picture();
    }
}

/* The picture that shows handed to the print service (File, Print), and what came of it said. */
static void print_the_picture(void) {
    char path[DIR_ROOM + VIEW_NAME + 2u];
    if (s.list.count == 0) {
        snprintf(s.said, sizeof s.said, "No picture is open.");
        return;
    }
    snprintf(path, sizeof path, "%s/%s", s.dir, s.list.name[s.list.at]);
    (void)print_file(PRINT_TOOL, path, s.said);
}

/* One of the things that can be asked for, done. */
static void act(uint32_t id) {
    struct canvas_rect space = picture_space();
    s.said[0] = '\0';
    switch (id) {
    case ID_CLOSE: s.closing = true; break;
    case ID_PRINT: print_the_picture(); break;
    case ID_ZOOM_IN: (void)view_zoom_by(&s.view, space, 1); break;
    case ID_ZOOM_OUT: (void)view_zoom_by(&s.view, space, -1); break;
    case ID_FIT: view_zoom_to(&s.view, space, VIEW_ZOOM_FIT); break;
    case ID_ACTUAL: view_zoom_to(&s.view, space, VIEW_ZOOM_ACTUAL); break;
    case ID_PREVIOUS: step_to(VIEW_PREVIOUS); break;
    case ID_NEXT: step_to(VIEW_NEXT); break;
    case ID_FIRST: step_to(VIEW_FIRST); break;
    case ID_LAST: step_to(VIEW_LAST); break;
    default: return;
    }
    s.stale = true;
}

static void on_key(uint32_t keysym) {
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        if (keys[i].keysym == keysym) {
            act(keys[i].id);
            return;
        }
    }
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* A press: on a button it does what the button says; on the picture it takes hold of it. */
static void on_press(int32_t x, int32_t y) {
    for (int b = PREVIOUS; b < BUTTONS; b++) {
        if (inside(button_box((enum button)b), x, y)) {
            act(button_ids[b]);
            return;
        }
    }
    s.dragging = inside(picture_space(), x, y);
    s.held_x = x, s.held_y = y;
}

/* The pointer moved or let go: a held picture follows it, as far as its edges. */
static void on_motion(const struct window_event *ev) {
    s.dragging = s.dragging && (ev->buttons & 1u) != 0;
    if (s.dragging && view_pan_by(&s.view, picture_space(), ev->x - s.held_x, ev->y - s.held_y)) {
        s.stale = true;
    }
    s.held_x = ev->x, s.held_y = ev->y;
}

/* The pointer is the menu bar's first; then the wheel zooms, a press is the
 * buttons' or the picture's, and anything else may be a drag. */
static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~s.buttons;
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (m.chosen != 0) {
        act(m.chosen);
    }
    if (m.taken || m.changed) {
        s.dragging = false;
        s.stale = s.stale || m.changed;
    } else if ((fresh & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        act((fresh & WHEEL_UP) != 0 ? ID_ZOOM_IN : ID_ZOOM_OUT);
    } else if ((fresh & 1u) != 0) {
        on_press(ev->x, ev->y);
    } else {
        on_motion(ev);
    }
}

/* The desktop asks for a window of that size (dragged larger, maximized, put
 * back): the window takes it, and the picture is fitted or kept within its
 * edges again. Sizes too small for the strip, and refused ones, change nothing. */
static void take_size(int32_t width, int32_t height) {
    if (width < LEAST_W || height < LEAST_H || ui_window_resize(&s.ui, &s.win, width, height) != 0) {
        return;
    }
    view_clamp(&s.view, picture_space());
    s.stale = true;
}

static void on_event(const struct window_event *ev) {
    switch (ev->kind) {
    case EV_POINTER: on_pointer(ev); break;
    case EV_KEY:
        if (ev->down != 0) {
            on_key(ev->keysym);
        }
        break;
    case EV_CONFIGURE: take_size(ev->x, ev->y); break;
    case EV_LOOK: s.stale = true; break;
    default: break;
    }
}

/* Events are taken while there are any, and the window is drawn once they
 * are all taken: a drag's many moves make one picture, not one each. */
static void run(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, s.stale ? 0 : 1000);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        } else if (s.stale) {
            draw_everything();
        }
    }
}

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n && canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    s.list = (struct view_list){.name = calloc(LIST_ROOM, VIEW_NAME), .room = LIST_ROOM};
    if (!load_font(font) || !canvas_font_is(&s.font, font) || s.list.name == NULL) {
        fprintf(stderr, "rio-pictures: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, START_W, START_H, "Pictures") != 0) {
        fprintf(stderr, "rio-pictures: %s\n", strerror(errno));
        return 1;
    }
    ui_window_resizable(&s.ui, &s.win);
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    open_a_path(argc > 1 ? argv[1] : NULL);
    draw_everything();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
