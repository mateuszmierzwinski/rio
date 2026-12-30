/* rio-paint — Paint (plan E5.2: "A paint program: pictures drawn and saved
 * on the native toolkit").
 *
 * A picture, white and 640 x 480 to begin with, drawn on with the pointer:
 * a pencil, a brush, an eraser, straight lines, rectangles, ellipses, a flood
 * of colour, and a tool that takes the colour under it. Every change can be
 * stepped back from and forward to again. A picture is opened from any file
 * the desktop's pictures are read from (PNG, JPEG) and saved as PNG; the
 * file is chosen with Files' chooser.
 *
 *   rio-paint [picture]
 *
 * What is drawn, kept and written is in draw.h, history.h and png.h; where
 * things stand in the window in panel.h. This file is the window. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "canvas.h"
#include "draw.h"
#include "effects.h"
#include "history.h"
#include "look.h"
#include "panel.h"
#include "picture.h"
#include "png.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"

#define PICTURES "/root/Pictures"
#define CHOOSER "/usr/bin/rio-files"
#define START_W 640
#define START_H 480
#define WIDEST 1024 /* a picture's size at the most: the window is the picture's size and does not scroll */
#define HIGHEST 768
#define WHITE 0xffffffffu
#define BLACK 0xff000000u
#define KEY_SHIFT_L 0xffe1u
#define KEY_SHIFT_R 0xffe2u
#define KEY_CONTROL_L 0xffe3u
#define KEY_CONTROL_R 0xffe4u

_Static_assert(PANEL_TOP == UI_CONTENT_TOP + UI_MENU_HEIGHT, "the panel begins under the menu bar");
_Static_assert(HISTORY_BYTES / (WIDEST * HIGHEST * 4u) >= 17u, "sixteen steps back for the largest picture");

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    struct ui_menu menu;
    struct canvas picture;
    struct history history;
    uint32_t tool;             /* an enum panel_tool */
    uint32_t pen;              /* the widths' box chosen */
    bool filled;               /* rectangles and ellipses with their inside */
    canvas_color colour;
    bool drawing;              /* the button went down on the picture and is still down */
    struct draw_point anchor;  /* where a shape began */
    struct draw_point last;    /* where a stroke has got to */
    struct canvas_rect previewed; /* the part of the picture the shape being dragged out last touched */
    struct draw_point pointer; /* in the picture's pixels */
    bool over;                 /* the pointer is over the picture */
    uint32_t buttons;          /* the pointer's, at the last event */
    bool control, shift;       /* held now */
    char path[512];            /* the picture's file, or "" */
    bool changed;              /* since it was saved or opened */
    char note[96];
    bool closing;              /* File, Close was chosen */
} s = {.tool = TOOL_PENCIL, .pen = 1, .colour = BLACK};

static struct ui_menu_item file_items[] = {{"New", COMMAND_NEW, false},         {"Open...", COMMAND_OPEN, false},
                                           {"Save", COMMAND_SAVE, false},       {"Save as...", COMMAND_SAVE_AS, false},
                                           {"Close", COMMAND_CLOSE, false}};
static struct ui_menu_item edit_items[] = {{"Undo", COMMAND_UNDO, false}, {"Redo", COMMAND_REDO, false}, {"Clear", COMMAND_CLEAR, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 5}, {"Edit", edit_items, 3}};

/* ── the window ────────────────────────────────────────────────────────── */

static canvas_color accent(void) {
    return canvas_rgba(58, 134, 255, 255);
}

static struct canvas_rect inset(struct canvas_rect r, int32_t by) {
    return (struct canvas_rect){r.x + by, r.y + by, r.w - 2 * by, r.h - 2 * by};
}

/* A box of the strip: lit when it is the one chosen, with its word in the middle (NULL: none). */
static void draw_plate(struct canvas_rect box, const char *label, bool lit) {
    struct canvas *c = &s.win.canvas;
    canvas_round_rect(c, box, 7, lit ? accent() : look_field(200));
    if (label != NULL) {
        (void)canvas_text(c, &s.font, box.x + (box.w - canvas_text_width(&s.font, 13.0f, label)) / 2, box.y + 18, 13.0f, label,
                          lit ? WHITE : look_ink());
    }
}

/* A width's box: a dot as wide as the pen it stands for. */
static void draw_a_width(uint32_t index) {
    struct canvas_rect box = panel_width_box(index);
    struct draw_pen dot = {.size = panel_width(index), .color = index == s.pen ? WHITE : look_ink()};
    draw_plate(box, NULL, index == s.pen);
    draw_stamp(&s.win.canvas, (struct draw_point){box.x + box.w / 2, box.y + box.h / 2}, &dot);
}

/* The strip down the left: the tools, the widths, the Filled switch; the chosen ones lit. */
static void draw_the_strip(void) {
    struct canvas_rect strip = {0, PANEL_TOP, panel_picture_box(0, 0).x, panel_colour_box(s.picture.height).y - PANEL_TOP};
    canvas_fill(&s.win.canvas, strip, UI_PAPER);
    for (uint32_t tool = 0; tool < TOOLS; tool++) {
        draw_plate(panel_tool_box(tool), panel_tool_name(tool), tool == s.tool);
    }
    for (uint32_t index = 0; index < PANEL_WIDTHS; index++) {
        draw_a_width(index);
    }
    draw_plate(panel_filled_box(), "Filled", s.filled);
    ui_damage(&s.ui, &s.win, strip);
}

/* A colour in a thin grey frame. */
static void draw_a_colour(struct canvas_rect box, canvas_color colour) {
    canvas_fill(&s.win.canvas, box, canvas_rgba(110, 116, 128, 255));
    canvas_fill(&s.win.canvas, inset(box, 1), colour);
}

/* The row under the picture: the colour in use under the strip, the palette right of it. */
static void draw_the_palette(void) {
    struct canvas_rect row = panel_colour_box(s.picture.height);
    row.x = 0, row.w = s.win.canvas.width;
    canvas_fill(&s.win.canvas, row, UI_PAPER);
    draw_a_colour(panel_colour_box(s.picture.height), s.colour);
    for (uint32_t i = 0; i < PANEL_SWATCHES; i++) {
        draw_a_colour(panel_swatch_box(s.picture.height, i), panel_swatch(i));
    }
    ui_damage(&s.ui, &s.win, row);
}

static const char *leaf(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

/* The status line: the picture's size, the tool, the file and the note at the left; where the pointer is at the right. */
static void draw_the_status(void) {
    struct canvas_rect box = panel_status_box(s.picture.width, s.picture.height);
    struct panel_status status = {.x = s.pointer.x, .y = s.pointer.y, .over = s.over, .width = s.picture.width,
                                  .height = s.picture.height, .tool = s.tool, .pen = s.pen, .name = leaf(s.path),
                                  .changed = s.changed, .note = s.note};
    char words[PANEL_STATUS], where[PANEL_POSITION];
    panel_status_text(&status, words);
    panel_position_text(&status, where);
    canvas_fill(&s.win.canvas, box, UI_PAPER);
    (void)canvas_text(&s.win.canvas, &s.font, PANEL_PAD, box.y + 15, 13.0f, words, look_ink());
    (void)canvas_text(&s.win.canvas, &s.font, box.w - PANEL_PAD - canvas_text_width(&s.font, 13.0f, where), box.y + 15, 13.0f, where,
                      look_grey());
    ui_damage(&s.ui, &s.win, box);
}

/* A part of the picture, in its own pixels, put into the window and shown. */
static void show_the_picture(struct canvas_rect part) {
    struct canvas_rect box = panel_picture_box(s.picture.width, s.picture.height);
    if (part.w <= 0 || part.h <= 0) {
        return;
    }
    canvas_copy(&s.win.canvas, box.x + part.x, box.y + part.y, &s.picture, part);
    ui_damage(&s.ui, &s.win, (struct canvas_rect){box.x + part.x, box.y + part.y, part.w, part.h});
}

static void show_all_of_the_picture(void) {
    show_the_picture((struct canvas_rect){0, 0, s.picture.width, s.picture.height});
}

/* The whole window: the menu bar and its open sheet last, over what is under them. */
static void draw_everything(void) {
    struct canvas_rect content = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height - UI_CONTENT_TOP};
    canvas_fill(&s.win.canvas, content, UI_PAPER);
    draw_the_strip();
    draw_the_palette();
    draw_the_status();
    show_all_of_the_picture();
    ui_menu_draw(&s.menu, &s.win.canvas);
    ui_damage(&s.ui, &s.win, content);
}

/* ── the picture ───────────────────────────────────────────────────────── */

/* A white picture; its px is NULL with no memory. */
static struct canvas blank(int32_t width, int32_t height) {
    struct canvas c = {malloc((size_t)width * (size_t)height * sizeof(uint32_t)), width, height, width};
    if (c.px != NULL) {
        canvas_fill(&c, (struct canvas_rect){0, 0, width, height}, WHITE);
    }
    return c;
}

/* The picture as it is now kept as a step that can be gone back to. */
static void keep_the_change(void) {
    if (!history_commit(&s.history, &s.picture)) {
        snprintf(s.note, sizeof s.note, "No memory to remember this step.");
    }
    s.changed = true;
}

/* A picture takes the place of the one there: the window is made its size,
 * and the steps back begin again with it. `fresh` is given away: it is freed
 * when the window cannot be made that size, and false comes back. */
static bool take_the_picture(struct canvas fresh) {
    struct canvas_rect size = panel_window(fresh.width, fresh.height);
    bool is_that_size = size.w == s.win.canvas.width && size.h == s.win.canvas.height;
    if (!is_that_size && ui_window_resize(&s.ui, &s.win, size.w, size.h) != 0) {
        snprintf(s.note, sizeof s.note, "The window could not be made that size: %s", strerror(errno));
        free(fresh.px);
        return false;
    }
    free(s.picture.px);
    s.picture = fresh;
    s.changed = false, s.drawing = false;
    if (!history_begin(&s.history, &s.picture)) {
        snprintf(s.note, sizeof s.note, "No memory to step back with.");
    }
    return true;
}

static void start_anew(void) {
    struct canvas fresh = blank(START_W, START_H);
    if (fresh.px == NULL) {
        snprintf(s.note, sizeof s.note, "No memory for a new picture.");
    } else if (take_the_picture(fresh)) {
        s.path[0] = '\0';
    }
}

/* A picture file opened in place of the picture there; said in the status line when it is not one, or too large. */
static void open_a_picture(const char *path) {
    struct canvas loaded = {0};
    if (picture_load(path, &loaded) != 0) {
        snprintf(s.note, sizeof s.note, "Not a picture that can be opened: %.40s", leaf(path));
        return;
    }
    if (loaded.width > WIDEST || loaded.height > HIGHEST) {
        snprintf(s.note, sizeof s.note, "%d x %d is too large: %d x %d at the most.", loaded.width, loaded.height, WIDEST, HIGHEST);
        free(loaded.px);
        return;
    }
    if (take_the_picture(loaded)) {
        snprintf(s.path, sizeof s.path, "%s", path);
    }
}

/* The picture written as the PNG file at `path`, which becomes its file. */
static void save_to(const char *path) {
    if (png_save(&s.picture, path) != 0) {
        snprintf(s.note, sizeof s.note, "Not saved: %s", strerror(errno));
        return;
    }
    if (path != s.path) {
        snprintf(s.path, sizeof s.path, "%s", path);
    }
    s.changed = false;
    snprintf(s.note, sizeof s.note, "Saved.");
}

/* ── Files' chooser ────────────────────────────────────────────────────── */

/* What comes out of `fd` until it ends, up to `room` - 1 bytes, as a string cut at its first line's end. */
static void read_a_line(int fd, char *line, size_t room) {
    size_t have = 0;
    ssize_t n;
    while (have + 1u < room && (n = read(fd, line + have, room - 1u - have)) > 0) {
        have += (size_t)n;
    }
    line[have] = '\0';
    line[strcspn(line, "\n")] = '\0';
}

/* **A file asked for with Files' chooser** (as Sound Recorder asks): the
 * chooser is run by itself with these arguments, no shell between, and its
 * one line of output is the path. False when it was closed. The window
 * waits for it and answers nothing meanwhile; the keys held when it was
 * asked are let go, because their release went to the chooser. */
static bool chosen_by(char *const argv[], char *path, size_t room) {
    int ends[2];
    pid_t child;
    (void)mkdir(PICTURES, 0755);
    if (pipe(ends) != 0) {
        return false;
    }
    child = fork();
    if (child == 0) {
        (void)dup2(ends[1], STDOUT_FILENO);
        close(ends[0]), close(ends[1]);
        execv(CHOOSER, argv);
        _exit(127);
    }
    close(ends[1]);
    path[0] = '\0';
    if (child > 0) {
        read_a_line(ends[0], path, room);
        (void)waitpid(child, NULL, 0);
    }
    close(ends[0]);
    s.control = s.shift = false;
    return path[0] == '/';
}

static bool ask_which_to_open(char *path, size_t room) {
    char *argv[] = {CHOOSER, "-choose", "open", PICTURES, NULL};
    return chosen_by(argv, path, room);
}

/* Where to save, the chooser offering the picture's own name, or "picture.png" for one that has none. */
static bool ask_where_to_save(char *path, size_t room) {
    char name[256];
    char *argv[] = {CHOOSER, "-choose", "save", "-name", name, PICTURES, NULL};
    snprintf(name, sizeof name, "%.240s", s.path[0] != '\0' ? leaf(s.path) : "picture.png");
    (void)png_name(name, sizeof name);
    return chosen_by(argv, path, room);
}

/* ── the commands ──────────────────────────────────────────────────────── */

static void open_one(void) {
    char path[sizeof s.path];
    if (ask_which_to_open(path, sizeof path)) {
        open_a_picture(path);
    }
}

static void save_as(void) {
    char path[sizeof s.path];
    if (!ask_where_to_save(path, sizeof path)) {
        return;
    }
    if (png_name(path, sizeof path)) {
        save_to(path);
    } else {
        snprintf(s.note, sizeof s.note, "Not saved: the name is too long.");
    }
}

/* Save: into the picture's own file when it is a PNG; a picture with no file, or opened from another kind, is asked where. */
static void save(void) {
    if (s.path[0] != '\0' && png_is_named(s.path)) {
        save_to(s.path);
    } else {
        save_as();
    }
}

static void close_the_window(void) {
    s.closing = true;
}

static void undo(void) {
    s.changed = history_undo(&s.history, &s.picture) || s.changed;
}

static void redo(void) {
    s.changed = history_redo(&s.history, &s.picture) || s.changed;
}

static void clear(void) {
    canvas_fill(&s.picture, (struct canvas_rect){0, 0, s.picture.width, s.picture.height}, WHITE);
    keep_the_change();
}

/* What does each command, by its number. */
static void (*const command_ways[COMMANDS])(void) = {
    [COMMAND_NEW] = start_anew,         [COMMAND_OPEN] = open_one, [COMMAND_SAVE] = save, [COMMAND_SAVE_AS] = save_as,
    [COMMAND_CLOSE] = close_the_window, [COMMAND_UNDO] = undo,     [COMMAND_REDO] = redo, [COMMAND_CLEAR] = clear};

/* What a menu's item or a key asks for is done, and the window drawn again. */
static void run(enum panel_command command) {
    s.note[0] = '\0';
    ui_menu_close(&s.menu);
    if (command < COMMANDS && command_ways[command] != NULL) {
        command_ways[command]();
    }
    draw_everything();
}

/* ── the tools ─────────────────────────────────────────────────────────── */

/* The pen as the strip has it now: the eraser's is white; Shift held fills a shape as the Filled switch does. */
static struct draw_pen pen_in_use(void) {
    return (struct draw_pen){.size = panel_pen_width(s.tool, s.pen), .color = s.tool == TOOL_ERASER ? WHITE : s.colour,
                             .filled = s.filled || s.shift};
}

/* The pencil's, the brush's and the eraser's: the tip put down where the button went down. */
static void begin_a_stroke(struct draw_point at) {
    struct draw_pen pen = pen_in_use();
    draw_stamp(&s.picture, at, &pen);
    s.last = at;
    show_the_picture(draw_bounds(&s.picture, at, at, pen.size));
}

/* The stroke carried on in a straight line to where the pointer is now. */
static void carry_the_stroke(struct draw_point to) {
    struct draw_pen pen = pen_in_use();
    draw_line(&s.picture, s.last, to, &pen);
    show_the_picture(draw_bounds(&s.picture, s.last, to, pen.size));
    s.last = to;
}

/* What draws each of the three shapes, by its tool. */
typedef void shape_drawn(struct canvas *, struct draw_point, struct draw_point, const struct draw_pen *);
static shape_drawn *const shapes[TOOLS] = {[TOOL_LINE] = draw_line, [TOOL_RECTANGLE] = draw_rect, [TOOL_ELLIPSE] = draw_ellipse};

/* The line, rectangle or ellipse from where the button went down to the
 * pointer, shown while the button is held: the picture is made what it was
 * before the shape and the shape drawn again. */
static void stretch_the_shape(struct draw_point to) {
    struct draw_pen pen = pen_in_use();
    struct canvas_rect now = draw_bounds(&s.picture, s.anchor, to, pen.size);
    (void)history_restore(&s.history, &s.picture);
    shapes[s.tool](&s.picture, s.anchor, to, &pen);
    show_the_picture(draw_union(s.previewed, now));
    s.previewed = now;
}

static void begin_a_shape(struct draw_point at) {
    s.anchor = at;
    s.previewed = (struct canvas_rect){0, 0, 0, 0};
    stretch_the_shape(at);
}

static void flood_from(struct draw_point at) {
    int64_t changed = draw_flood(&s.picture, at, s.colour);
    if (changed < 0) {
        snprintf(s.note, sizeof s.note, "No memory to fill with.");
    } else if (changed > 0) {
        keep_the_change();
        show_all_of_the_picture();
    }
}

static void take_the_colour(struct draw_point at) {
    if (draw_pick(&s.picture, at, &s.colour)) {
        draw_the_palette();
    }
}

/* What a tool does when the button goes down on the picture, while the
 * pointer moves with it held, and when it is let go (NULL: nothing). */
struct tool_way {
    void (*press)(struct draw_point at);
    void (*drag)(struct draw_point to);
    void (*release)(void);
};

static const struct tool_way tool_ways[TOOLS] = {
    [TOOL_PENCIL] = {begin_a_stroke, carry_the_stroke, keep_the_change},
    [TOOL_BRUSH] = {begin_a_stroke, carry_the_stroke, keep_the_change},
    [TOOL_ERASER] = {begin_a_stroke, carry_the_stroke, keep_the_change},
    [TOOL_LINE] = {begin_a_shape, stretch_the_shape, keep_the_change},
    [TOOL_RECTANGLE] = {begin_a_shape, stretch_the_shape, keep_the_change},
    [TOOL_ELLIPSE] = {begin_a_shape, stretch_the_shape, keep_the_change},
    [TOOL_FILL] = {flood_from, NULL, NULL},
    [TOOL_PICK] = {take_the_colour, take_the_colour, NULL},
};

/* ── the pointer and the keys ──────────────────────────────────────────── */

/* The button went down: on the picture the tool begins; on the strip or the palette the choice is taken. */
static void on_press(struct panel_hit hit) {
    s.note[0] = '\0';
    switch (hit.part) {
    case PART_PICTURE:
        s.drawing = true;
        tool_ways[s.tool].press((struct draw_point){hit.x, hit.y});
        return;
    case PART_TOOL: s.tool = hit.index; break;
    case PART_WIDTH: s.pen = hit.index; break;
    case PART_FILLED: s.filled = !s.filled; break;
    case PART_SWATCH: s.colour = panel_swatch(hit.index); break;
    default: return;
    }
    draw_the_strip();
    draw_the_palette();
}

static void on_drag(struct draw_point to) {
    if (tool_ways[s.tool].drag != NULL) {
        tool_ways[s.tool].drag(to);
    }
}

static void on_release(void) {
    s.drawing = false;
    if (tool_ways[s.tool].release != NULL) {
        tool_ways[s.tool].release();
    }
}

/* The menu bar has the pointer first, but not while something is being drawn. True when the event was its own. */
static bool the_menu_took(const struct window_event *ev) {
    struct ui_menu_result m = {0};
    if (!s.drawing) {
        m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    }
    if (m.chosen != 0) {
        run((enum panel_command)m.chosen);
    } else if (m.taken || m.changed) {
        draw_everything();
    }
    return m.taken || m.changed || m.chosen != 0;
}

static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, was_down = (s.buttons & 1u) != 0;
    struct panel_hit hit = panel_hit_at(s.picture.width, s.picture.height, ev->x, ev->y);
    struct canvas_rect box = panel_picture_box(s.picture.width, s.picture.height);
    s.buttons = ev->buttons;
    if (the_menu_took(ev)) {
        return;
    }
    s.pointer = (struct draw_point){ev->x - box.x, ev->y - box.y};
    s.over = hit.part == PART_PICTURE;
    if (down && !was_down) {
        on_press(hit);
    } else if (down && s.drawing) {
        on_drag(s.pointer);
    } else if (!down && s.drawing) {
        on_release();
    }
    draw_the_status();
}

/* Whether the key is one that is held with others, noted as it goes down and up. */
static bool is_a_modifier(const struct window_event *ev) {
    if (ev->keysym == KEY_CONTROL_L || ev->keysym == KEY_CONTROL_R) {
        s.control = ev->down != 0;
        return true;
    }
    if (ev->keysym == KEY_SHIFT_L || ev->keysym == KEY_SHIFT_R) {
        s.shift = ev->down != 0;
        return true;
    }
    return false;
}

/* A key with Control held is a command (panel_shortcut); nothing is typed into a picture, and nothing interrupts a stroke. */
static void on_key(const struct window_event *ev) {
    enum panel_command command;
    if (is_a_modifier(ev) || ev->down == 0 || !s.control || s.drawing) {
        return;
    }
    command = panel_shortcut(ev->keysym, s.shift);
    if (command != COMMAND_NONE) {
        run(command);
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY) {
        on_key(ev);
    } else if (ev->kind == EV_LOOK) {
        draw_everything();
    }
}

/* Events taken until the window is closed, by its box or by File, Close, or the display server is gone. */
static void take_events(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, 1000);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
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

/* The window opened at the size of the picture a new one has, and that picture made. False with errno when either cannot be. */
static bool open_the_window(void) {
    struct canvas_rect size = panel_window(START_W, START_H);
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, size.w, size.h, "Paint") != 0) {
        return false;
    }
    s.picture = blank(START_W, START_H);
    if (s.picture.px == NULL || !history_begin(&s.history, &s.picture)) {
        errno = ENOMEM;
        return false;
    }
    ui_menu_init(&s.menu, &s.font, UI_CONTENT_TOP, titles, 2);
    return true;
}

int main(int argc, char **argv) {
    static const char font[] = "/usr/share/fonts/inter/Inter-Medium.ttf";
    if (!load_font(font) || !canvas_font_is(&s.font, font)) {
        fprintf(stderr, "rio-paint: no font\n");
        return 1;
    }
    if (!open_the_window()) {
        fprintf(stderr, "rio-paint: %s\n", strerror(errno));
        return 1;
    }
    if (argc > 1) {
        open_a_picture(argv[1]);
    }
    draw_everything();
    take_events();
    history_end(&s.history);
    free(s.picture.px);
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
