#define _GNU_SOURCE
#include "tool.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "clipboard.h"
#include "editor.h"
#include "effects.h"
#include "geom.h"
#include "keytext.h"
#include "look.h"
#include "panel.h"
#include "render.h"
#include "store.h"
#include "ui_menu.h"

#define LABEL_PX 13.0f
#define IDLE_MS 1000
#define FILES "/usr/bin/rio-files"
#define INSTALLED "/usr/bin/rio-shot"
#define NOTE_MAX (SHOT_PATH_MAX + 64)

enum {
    ID_FOLDER = 1, ID_SAVE, ID_SAVE_COPY, ID_QUIT, ID_UNDO, ID_REDO, ID_COPY_PATH, ID_DISCARD,
    ID_TAKE, ID_SCREEN, ID_REGION, ID_WINDOW,
};

static struct ui_menu_item file_items[] = {
    {"Open the pictures folder", ID_FOLDER, false}, {NULL, 0, false}, {"Save", ID_SAVE, false},
    {"Save a copy", ID_SAVE_COPY, false},           {NULL, 0, false}, {"Quit", ID_QUIT, false},
};
static struct ui_menu_item edit_items[] = {
    {"Undo", ID_UNDO, false}, {"Redo", ID_REDO, false}, {NULL, 0, false}, {"Copy path", ID_COPY_PATH, false},
    {"Discard marks", ID_DISCARD, false},
};
#define FIRST_MODE_ITEM 2
static struct ui_menu_item picture_items[] = {
    {"Take picture", ID_TAKE, false}, {NULL, 0, false},           {"Whole screen", ID_SCREEN, false},
    {"Region", ID_REGION, false},     {"Window", ID_WINDOW, false},
};
static struct ui_menu_title titles[] = {{"File", file_items, 6}, {"Edit", edit_items, 5}, {"Picture", picture_items, 5}};

static struct {
    struct ui *ui;
    struct ui_window win;
    const struct canvas_font *font;
    struct ui_menu menu;
    struct clipboard_area *clip; /* NULL: Copy path does nothing */
    const char *self;
    enum shot_mode mode;
    uint32_t delay;           /* which of the delay choices */
    struct canvas picture;    /* as it was taken; px NULL: there is none */
    struct canvas base;       /* the picture with the finished marks, at its own size: what Save writes */
    struct canvas sheet;      /* the base with the mark being made: what the window shows scaled */
    uint32_t base_of;         /* the marks' change count the base was drawn at */
    char path[SHOT_PATH_MAX]; /* the file this run made of the picture */
    char folder[SHOT_PATH_MAX];
    struct tm when;
    char note[NOTE_MAX];      /* the line at the foot */
    struct editor editor;
    uint32_t buttons;         /* the pointer's, at its last event */
    bool on_sheet;            /* the button went down on the picture */
    bool control, shift;
    bool stale;               /* the window does not show what is so */
    bool closing;
} s;

/* ── the picture ───────────────────────────────────────────────────────── */

static bool has_picture(void) {
    return s.picture.px != NULL;
}

static size_t picture_bytes(void) {
    return (size_t)s.picture.width * (size_t)s.picture.height * 4u;
}

static void say(const char *words, const char *more) {
    snprintf(s.note, sizeof s.note, "%s%s", words, more);
    s.stale = true;
}

/* Where the picture stands in the window. */
static struct canvas_rect shown_at(void) {
    return geom_fit(panel_sheet(), s.picture.width, s.picture.height);
}

/* The base drawn again when the marks changed since, then the sheet from it with the mark being made. */
static void compose(void) {
    if (s.base_of != s.editor.marks.changes) {
        memcpy(s.base.px, s.picture.px, picture_bytes());
        render_marks(&s.base, &s.editor.marks, s.font);
        s.base_of = s.editor.marks.changes;
    }
    memcpy(s.sheet.px, s.base.px, picture_bytes());
    render_open(&s.sheet, &s.editor.marks, s.font);
}

/* The window takes a taken picture over, with room for its base and its sheet. False with no memory: no picture then. */
static bool adopt(struct take *taken) {
    s.picture = taken->picture;
    s.base = s.sheet = s.picture;
    s.base.px = malloc(picture_bytes());
    s.sheet.px = malloc(picture_bytes());
    if (s.base.px == NULL || s.sheet.px == NULL) {
        free(s.base.px), free(s.sheet.px), free(s.picture.px);
        s.picture.px = s.base.px = s.sheet.px = NULL;
        return false;
    }
    snprintf(s.path, sizeof s.path, "%s", taken->path);
    snprintf(s.folder, sizeof s.folder, "%s", taken->folder);
    s.when = taken->when;
    s.base_of = s.editor.marks.changes - 1u; /* not drawn yet */
    taken->picture.px = NULL;
    return true;
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static bool is_chosen(enum panel_group group, uint32_t index) {
    switch (group) {
    case PANEL_MODE:
        return (uint32_t)s.mode == index;
    case PANEL_DELAY:
        return s.delay == index;
    case PANEL_TOOL:
        return (uint32_t)s.editor.tool == index;
    case PANEL_COLOUR:
        return s.editor.colour == index;
    case PANEL_SIZE:
        return s.editor.size == index;
    default:
        return false;
    }
}

/* What a control shows on its plate: its words, a colour, or a dot as wide as the thickness. */
static void draw_the_face(enum panel_group group, uint32_t index, struct canvas_rect box) {
    struct canvas *c = &s.win.canvas;
    const char *label = panel_label(group, index);
    int32_t dot = 4 + (int32_t)index * 5;
    if (label != NULL) {
        (void)canvas_text(c, s.font, box.x + (box.w - canvas_text_width(s.font, LABEL_PX, label)) / 2, box.y + 19, LABEL_PX, label,
                          look_ink());
    } else if (group == PANEL_COLOUR) {
        canvas_round_rect(c, (struct canvas_rect){box.x + 6, box.y + 6, box.w - 12, box.h - 12}, 8, editor_colour(index));
    } else {
        canvas_round_rect(c, (struct canvas_rect){box.x + (box.w - dot) / 2, box.y + (box.h - dot) / 2, dot, dot}, dot / 2, look_ink());
    }
}

/* One control: a plate, fuller and inside a line of the lesser ink when it is the one chosen. */
static void draw_a_control(enum panel_group group, uint32_t index) {
    struct canvas *c = &s.win.canvas;
    struct canvas_rect box = panel_box(group, index), plate = {box.x + 2, box.y + 2, box.w - 4, box.h - 4};
    if (is_chosen(group, index)) {
        canvas_round_rect(c, (struct canvas_rect){box.x + 1, box.y + 1, box.w - 2, box.h - 2}, 7, look_grey());
        canvas_round_rect(c, plate, 6, look_field(255));
    } else {
        canvas_round_rect(c, plate, 6, look_field(130));
    }
    draw_the_face(group, index, box);
}

static void draw_the_controls(void) {
    for (uint32_t group = 0; group < PANEL_GROUPS; group++) {
        for (uint32_t index = 0; index < panel_count((enum panel_group)group); index++) {
            draw_a_control((enum panel_group)group, index);
        }
    }
}

/* The picture with its marks, scaled into its place; a plain field when there is none. */
static void draw_the_sheet(void) {
    struct canvas_rect room = panel_sheet();
    canvas_round_rect(&s.win.canvas, room, 8, look_field(60));
    if (has_picture()) {
        compose();
        canvas_scale(&s.win.canvas, shown_at(), &s.sheet, (struct canvas_rect){0, 0, s.sheet.width, s.sheet.height});
    }
}

static void draw_the_note(void) {
    struct canvas_rect at = panel_status();
    (void)canvas_text(&s.win.canvas, s.font, at.x, at.y + 16, LABEL_PX, s.note, look_grey());
}

/* Everything under the tab, the menu and its open list last, over the rest. */
static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, PANEL_W, PANEL_H - UI_CONTENT_TOP};
    for (uint32_t mode = 0; mode < SHOT_MODES; mode++) {
        picture_items[FIRST_MODE_ITEM + mode].checked = (uint32_t)s.mode == mode;
    }
    do {
        ui_draw_begin(s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        draw_the_controls();
        draw_the_sheet();
        draw_the_note();
        ui_menu_draw(&s.menu, &s.win.canvas);
    } while (!ui_draw_end(s.ui, &s.win));
    ui_damage(s.ui, &s.win, body);
    s.stale = false;
}

/* ── what the buttons do ───────────────────────────────────────────────── */

/* This program ended and started again to take a picture as the window's
 * choices say and show it. The window is closed first: it must not be in
 * its own picture. Comes back only when nothing could be started. */
static void take(void) {
    const struct shot_args args = {true, s.mode, panel_delay_seconds(s.delay), true};
    char delay[SHOT_DELAY_TEXT], exe[SHOT_PATH_MAX];
    const char *argv[SHOT_ARGV];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1u);
    if (!shot_command(&args, s.self != NULL ? s.self : INSTALLED, delay, argv)) {
        return;
    }
    ui_window_close(s.ui, &s.win);
    ui_disconnect(s.ui);
    if (n > 0) {
        exe[n] = '\0';
        (void)execv(exe, (char *const *)argv);
    }
    if (s.self != NULL) {
        (void)execv(s.self, (char *const *)argv);
    }
    (void)execv(INSTALLED, (char *const *)argv);
    fprintf(stderr, "rio-shot: cannot start again: %s\n", strerror(errno));
    exit(1);
}

/* Whether there is a picture to keep; says so at the foot when not. */
static bool there_is_a_picture(void) {
    if (!has_picture()) {
        say("There is no picture: take one first", "");
    }
    return has_picture();
}

/* The picture with its marks written over the file this run made of it. */
static void save(void) {
    if (!there_is_a_picture()) {
        return;
    }
    (void)editor_settle(&s.editor);
    compose();
    if (store_over(s.path, &s.base) == 0) {
        say("Saved with its marks: ", s.path);
    } else {
        say("Could not be saved: ", strerror(errno));
    }
}

/* The same written as a new file beside it, under the next name that is free. */
static void save_a_copy(void) {
    char copy[SHOT_PATH_MAX];
    if (!there_is_a_picture()) {
        return;
    }
    (void)editor_settle(&s.editor);
    compose();
    if (store_new(s.folder, &s.when, &s.base, copy, sizeof copy) == 0) {
        say("Copy saved: ", copy);
    } else {
        say("The copy could not be saved: ", strerror(errno));
    }
}

static void copy_the_path(void) {
    if (there_is_a_picture() && s.clip != NULL) {
        clipboard_put(s.clip, s.path, (uint32_t)strlen(s.path));
        say("Path copied: ", s.path);
    }
}

/* The folder shown by Files, as a program of its own that nobody waits for (SIGCHLD is ignored: tool_run). */
static void open_the_folder(void) {
    char folder[SHOT_PATH_MAX];
    if (store_folder(getenv("HOME"), folder, sizeof folder) != 0) {
        say("The pictures folder could not be made: ", strerror(errno));
    } else if (fork() == 0) {
        execl(FILES, "rio-files", folder, (char *)NULL);
        _exit(127);
    }
}

static void undo_or_redo(bool redo) {
    if (redo ? editor_redo(&s.editor) : editor_undo(&s.editor)) {
        s.stale = true;
    }
}

static void file_button(uint32_t index) {
    switch (index) {
    case PANEL_SAVE:
        save();
        break;
    case PANEL_SAVE_COPY:
        save_a_copy();
        break;
    case PANEL_COPY_PATH:
        copy_the_path();
        break;
    default:
        editor_discard(&s.editor);
        break;
    }
}

/* A choice of the markup row made: a tool, a colour, a thickness, or a step back or forward. */
static void on_markup_control(struct panel_control hit) {
    switch (hit.group) {
    case PANEL_TOOL:
        (void)editor_choose_tool(&s.editor, (enum editor_tool)hit.index);
        break;
    case PANEL_COLOUR:
        (void)editor_choose_colour(&s.editor, hit.index);
        break;
    case PANEL_SIZE:
        (void)editor_choose_size(&s.editor, hit.index);
        break;
    default:
        undo_or_redo(hit.index == PANEL_REDO);
        break;
    }
}

/* A control pressed. */
static void on_control(struct panel_control hit) {
    s.stale = true;
    switch (hit.group) {
    case PANEL_MODE:
        s.mode = (enum shot_mode)hit.index;
        break;
    case PANEL_DELAY:
        s.delay = hit.index;
        break;
    case PANEL_TAKE:
        take();
        break;
    case PANEL_FILE:
        file_button(hit.index);
        break;
    default:
        on_markup_control(hit);
        break;
    }
}

/* A menu item as the control that does the same, for those that have one. False for the others. */
static bool control_of_item(uint32_t id, struct panel_control *hit) {
    static const struct panel_control of[] = {
        [ID_SAVE] = {PANEL_FILE, PANEL_SAVE},     [ID_SAVE_COPY] = {PANEL_FILE, PANEL_SAVE_COPY},
        [ID_UNDO] = {PANEL_HISTORY, PANEL_UNDO},  [ID_REDO] = {PANEL_HISTORY, PANEL_REDO},
        [ID_COPY_PATH] = {PANEL_FILE, PANEL_COPY_PATH}, [ID_DISCARD] = {PANEL_FILE, PANEL_DISCARD},
        [ID_TAKE] = {PANEL_TAKE, 0},              [ID_SCREEN] = {PANEL_MODE, SHOT_SCREEN},
        [ID_REGION] = {PANEL_MODE, SHOT_REGION},  [ID_WINDOW] = {PANEL_MODE, SHOT_WINDOW},
    };
    if (id == ID_FOLDER || id == ID_QUIT || id >= sizeof of / sizeof of[0]) {
        return false;
    }
    *hit = of[id];
    return true;
}

static void on_menu(uint32_t id) {
    struct panel_control hit;
    if (control_of_item(id, &hit)) {
        on_control(hit);
    } else if (id == ID_FOLDER) {
        open_the_folder();
    } else if (id == ID_QUIT) {
        s.closing = true;
    }
}

/* ── events ────────────────────────────────────────────────────────────── */

/* The button going down: on a control, or on the picture, where the editor takes it. */
static void on_press(int32_t x, int32_t y) {
    struct panel_control hit;
    struct geom_point at;
    if (panel_at(x, y, &hit)) {
        on_control(hit);
    } else if (has_picture() && geom_inside(shown_at(), x, y) &&
               geom_to_picture(shown_at(), s.picture.width, s.picture.height, x, y, &at)) {
        s.on_sheet = true;
        s.stale = editor_press(&s.editor, at) || s.stale;
    }
}

/* The pointer moving with the button down on the picture, or the button coming up there. */
static void on_the_sheet(int32_t x, int32_t y, bool down) {
    struct geom_point at;
    if (!has_picture() || !geom_to_picture(shown_at(), s.picture.width, s.picture.height, x, y, &at)) {
        s.on_sheet = false;
        return;
    }
    s.stale = (down ? editor_move(&s.editor, at) : editor_release(&s.editor, at)) || s.stale;
    s.on_sheet = down;
}

/* The pointer is the menu's first; what it did not take goes to the controls and the picture. */
static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, was_down = (s.buttons & 1u) != 0;
    struct ui_menu_result m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    s.buttons = ev->buttons;
    if (m.chosen != 0) {
        on_menu(m.chosen);
    }
    if (m.taken || m.changed) {
        s.stale = true;
    } else if (down && !was_down) {
        on_press(ev->x, ev->y);
    } else if (s.on_sheet) {
        on_the_sheet(ev->x, ev->y, down);
    }
}

/* A key with Control held: Z takes back (with Shift, does again), Y does again, S saves. */
static void on_shortcut(uint32_t keysym) {
    uint32_t key = keytext_lower(keysym);
    if (key == 'z') {
        undo_or_redo(s.shift);
    } else if (key == 'y') {
        undo_or_redo(true);
    } else if (key == 's') {
        save();
    }
}

/* A key going down. Escape shuts an open menu first; a label being typed
 * takes every key; otherwise Return takes a picture and 1, 2, 3 choose of what. */
static void on_key_down(uint32_t keysym) {
    if (ui_menu_is_open(&s.menu)) {
        if (keysym == KEY_ESCAPE) {
            ui_menu_close(&s.menu);
            s.stale = true;
        }
    } else if (s.control) {
        on_shortcut(keysym);
    } else if (editor_key(&s.editor, keysym)) {
        s.stale = true;
    } else if (keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER) {
        take();
    } else if (keysym >= '1' && keysym <= '3') {
        s.mode = (enum shot_mode)(keysym - '1');
        s.stale = true;
    }
}

/* The keyboard: which Control and Shift keys are held is kept, a key going down is acted on. */
static void on_key(const struct window_event *ev) {
    if (ev->keysym == KEY_CONTROL_L || ev->keysym == KEY_CONTROL_R) {
        s.control = ev->down != 0;
    } else if (ev->keysym == KEY_SHIFT_L || ev->keysym == KEY_SHIFT_R) {
        s.shift = ev->down != 0;
    } else if (ev->down != 0) {
        on_key_down(ev->keysym);
    }
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY) {
        on_key(ev);
    } else if (ev->kind == EV_LOOK) {
        s.stale = true; /* light or dark changed */
    }
}

/* Events are taken while they come, and the window is drawn when none waits: a stroke is many of them. */
static void run(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(s.ui, &ev, s.stale ? 0 : IDLE_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        } else if (s.stale) {
            draw();
        }
    }
}

/* The line at the foot as the window opens: where the picture is and how large, or why there is none. */
static void first_note(const struct tool_start *start) {
    char size[48];
    if (has_picture()) {
        snprintf(size, sizeof size, "     %d \u00d7 %d", (int)s.picture.width, (int)s.picture.height);
        snprintf(s.note, sizeof s.note, "%s%s", s.path, size);
    } else {
        snprintf(s.note, sizeof s.note, "%s", start->note != NULL ? start->note : "No picture taken yet");
    }
}

int tool_run(const struct tool_start *start) {
    memset(&s, 0, sizeof s);
    s.ui = start->ui, s.font = start->font, s.self = start->self;
    s.mode = start->mode, s.delay = panel_delay_choice(start->delay);
    editor_init(&s.editor, s.font);
    if (ui_window_open(s.ui, &s.win, PANEL_W, PANEL_H, "Screenshot") != 0) {
        return 1;
    }
    if (start->taken != NULL && !adopt(start->taken)) {
        say("No memory to show the picture; it is saved: ", start->taken->path);
    } else {
        first_note(start);
    }
    (void)signal(SIGCHLD, SIG_IGN); /* Files, once started, is nobody's to wait for */
    s.clip = clipboard_open();
    ui_menu_init(&s.menu, s.font, UI_CONTENT_TOP, titles, 3);
    draw();
    run();
    editor_free(&s.editor);
    free(s.base.px), free(s.sheet.px), free(s.picture.px);
    ui_window_close(s.ui, &s.win);
    return 0;
}
