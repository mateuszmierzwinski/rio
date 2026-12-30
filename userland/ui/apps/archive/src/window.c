#define _GNU_SOURCE
#include "window.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "chooser.h"
#include "effects.h"
#include "face.h"
#include "fmt.h"
#include "keys.h"
#include "layout.h"
#include "look.h"
#include "outname.h"
#include "place.h"
#include "select.h"
#include "tree.h"
#include "ui_menu.h"

#define IDLE_MS 1000
#define WORK_MS 30         /* how long the tool is waited for between looks at the events */
#define DOUBLE_CLICK 0.4   /* seconds */
#define WHEEL_ROWS 3
#define NOTE_MAX 240
#define UP_ROW "Up"

enum {
    ID_OPEN = 1, ID_NEW_FROM_FILE, ID_NEW_FROM_FOLDER, ID_EXTRACT_ALL, ID_EXTRACT_SELECTED, ID_CLOSE,
    ID_BY_NAME, ID_BY_SIZE, ID_BY_DATE,
};

static struct ui_menu_item file_items[] = {
    {"Open archive\u2026", ID_OPEN, false},
    {"New archive from a file\u2026", ID_NEW_FROM_FILE, false},
    {"New archive from a folder\u2026", ID_NEW_FROM_FOLDER, false},
    {NULL, 0, false},
    {"Extract all\u2026", ID_EXTRACT_ALL, false},
    {"Extract selected\u2026", ID_EXTRACT_SELECTED, false},
    {NULL, 0, false},
    {"Close", ID_CLOSE, false},
};
static struct ui_menu_item view_items[] = {
    {"Sort by name", ID_BY_NAME, true}, {"Sort by size", ID_BY_SIZE, false}, {"Sort by date", ID_BY_DATE, false},
};
static struct ui_menu_title titles[] = {{"File", file_items, 8}, {"View", view_items, 3}};

static struct {
    struct ui *ui;
    struct ui_window win;
    const struct canvas_font *font;
    struct ui_menu menu;
    struct layout l;
    struct flow *flow;
    struct archive archive;
    struct tree tree;
    struct selection selected;  /* over the tree's rows */
    int32_t scroll;             /* rows scrolled away at the top */
    bool opening;               /* the flow that runs is an archive being opened */
    bool sheet;                 /* the sheet shows */
    char progress[FLOW_LINE];   /* the progress line as it was drawn last */
    long tick;                  /* half seconds, as drawn last: the dots on the sheet move */
    char note[NOTE_MAX];        /* words at the foot in place of the archive's line; "": none */
    char home[OUT_PATH_MAX];    /* where the chooser starts */
    uint32_t buttons;           /* the pointer's, at its last event */
    int32_t clicked;            /* the row pressed last, for the double click */
    double clicked_at;
    bool control, shift;
    bool stale;                 /* the window does not show what is so */
    bool closing;
} w;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

__attribute__((format(printf, 1, 2))) static void note(const char *format, ...) {
    va_list words;
    va_start(words, format);
    (void)vsnprintf(w.note, sizeof w.note, format, words);
    va_end(words);
    w.stale = true;
}

/* ── the rows ──────────────────────────────────────────────────────────── */

/* 1 when the list starts with the row that goes up, 0 at the archive's top. */
static int32_t up_rows(void) {
    return w.tree.folder[0] != '\0' ? 1 : 0;
}

static int32_t shown_rows(void) {
    return (int32_t)w.tree.rows + up_rows();
}

/* The list shows another folder of the archive: nothing selected, from its top. */
static void folder_changed(void) {
    (void)selection_over(&w.selected, w.tree.rows);
    w.scroll = 0, w.clicked = -1, w.stale = true;
}

static void go_up(void) {
    if (tree_up(&w.tree, &w.archive.entries)) {
        folder_changed();
    }
}

static void go_into(uint32_t row) {
    if (tree_enter(&w.tree, &w.archive.entries, row)) {
        folder_changed();
    }
}

static void sort_by(enum tree_sort sort) {
    tree_sort_by(&w.tree, sort);
    selection_none(&w.selected);
    for (uint32_t i = 0; i < 3; i++) {
        view_items[i].checked = (uint32_t)w.tree.sort == i;
    }
    w.stale = true;
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static struct face face(void) {
    return (struct face){&w.win.canvas, w.font};
}

static void draw_the_buttons(void) {
    static const char *const labels[LAYOUT_BUTTONS] = {"Open archive\u2026", "Extract all", "Extract selected"};
    const struct face f = face();
    bool live[LAYOUT_BUTTONS] = {true, w.archive.listed, w.archive.listed && w.selected.count != 0};
    for (int32_t i = 0; i < LAYOUT_BUTTONS; i++) {
        face_button(&f, layout_button(&w.l, (enum layout_button)i), labels[i], live[i]);
    }
}

/* Where we are: the archive's name, then the folders walked into. */
static void draw_the_path(void) {
    char folder[OUT_PATH_MAX], name[OUT_NAME_MAX] = "", line[OUT_NAME_MAX + TREE_PATH_MAX + 8];
    const struct face f = face();
    struct canvas_rect at = layout_path(&w.l);
    if (!w.archive.listed) {
        face_text(&f, at.x + 4, at.y + 16, at.w - 8, "No archive is open", look_grey());
        return;
    }
    (void)out_split(w.archive.path, folder, sizeof folder, name, sizeof name);
    snprintf(line, sizeof line, "%s  /  %s", name, w.tree.folder);
    face_text(&f, at.x + 4, at.y + 16, at.w - 8, line, look_ink());
}

static void draw_the_titles(void) {
    static const char *const names[LAYOUT_COLUMNS] = {"Name", "Size", "Date", "Kind"};
    const struct face f = face();
    char label[32];
    canvas_round_rect(&w.win.canvas, layout_titles(&w.l), 5, look_field(90));
    for (int32_t i = 0; i < LAYOUT_COLUMNS; i++) {
        struct canvas_rect at = layout_column(&w.l, (enum layout_column)i);
        bool sorted = (int32_t)w.tree.sort == i;
        snprintf(label, sizeof label, "%s%s", names[i], !sorted ? "" : w.tree.backwards ? "  \u2193" : "  \u2191");
        face_text(&f, at.x + 8, at.y + 16, at.w - 12, label, sorted ? look_ink() : look_grey());
    }
}

/* A small mark before a name: a folder's is wide and coloured, a file's upright and grey. */
static void draw_the_mark(struct canvas_rect row, bool folder) {
    if (folder) {
        canvas_round_rect(&w.win.canvas, (struct canvas_rect){row.x + 8, row.y + 7, 14, 11}, 3, canvas_rgba(226, 172, 60, 255));
    } else {
        canvas_round_rect(&w.win.canvas, (struct canvas_rect){row.x + 10, row.y + 5, 10, 14}, 2, look_grey());
    }
}

/* One of the tree's rows: its mark and name, its size, date and kind under their titles. */
static void draw_an_entry(uint32_t index, struct canvas_rect at) {
    const struct tree_row *row = &w.tree.row[index];
    const struct face f = face();
    char name[ENTRY_NAME_MAX], size[FMT_SIZE], date[FMT_DATE];
    struct canvas_rect column = layout_column(&w.l, COLUMN_NAME);
    int32_t base = at.y + 17;
    snprintf(name, sizeof name, "%.*s", (int)row->length, row->name);
    fmt_size(row->size, size, sizeof size);
    fmt_date(row->time, date, sizeof date);
    if (selection_has(&w.selected, index)) {
        canvas_round_rect(&w.win.canvas, at, 5, look_field(190));
    }
    draw_the_mark(at, row->type == ENTRY_DIR);
    face_text(&f, column.x + 30, base, column.w - 36, name, look_ink());
    column = layout_column(&w.l, COLUMN_SIZE);
    face_text_right(&f, column.x, base, column.w - 12, size, look_grey());
    column = layout_column(&w.l, COLUMN_DATE);
    face_text(&f, column.x + 8, base, column.w - 12, date, look_grey());
    column = layout_column(&w.l, COLUMN_KIND);
    face_text(&f, column.x + 8, base, column.w - 12, fmt_type(row->type), look_grey());
}

/* The rows the list has room for, from the one scrolled to; the first may be the row that goes up. */
static void draw_the_rows(void) {
    const struct face f = face();
    struct canvas_rect list = layout_list(&w.l);
    for (int32_t i = 0; i < layout_rows(&w.l) && w.scroll + i < shown_rows(); i++) {
        struct canvas_rect at = {list.x, list.y + i * LAYOUT_ROW, list.w, LAYOUT_ROW};
        int32_t row = w.scroll + i - up_rows();
        if (row < 0) {
            draw_the_mark(at, true);
            face_text(&f, at.x + 30, at.y + 17, at.w - 40, UP_ROW, look_ink());
        } else {
            draw_an_entry((uint32_t)row, at);
        }
    }
}

/* The foot line's words: a note when there is one, else what the archive is and how much it holds. */
static void foot_words(char *line, size_t room) {
    char packed[FMT_SIZE], unpacked[FMT_SIZE], more[48] = "";
    const struct archive *a = &w.archive;
    if (w.note[0] != '\0' || !a->listed) {
        snprintf(line, room, "%s", w.note[0] != '\0' ? w.note : "Open an archive to see what is in it");
        return;
    }
    fmt_size(a->packed, packed, sizeof packed);
    fmt_size(a->entries.unpacked, unpacked, sizeof unpacked);
    if (a->entries.more != 0) {
        snprintf(more, sizeof more, " (%u shown, and %u more)", (unsigned)a->entries.n, (unsigned)a->entries.more);
    }
    if (a->single) {
        snprintf(line, room, "%s  \u00b7  %s on disk  \u00b7  Extract all unpacks it", kind_label(a->kind, true), packed);
    } else {
        snprintf(line, room, "%s  \u00b7  %llu entries%s  \u00b7  %s on disk  \u00b7  %s unpacked  \u00b7  %u selected", kind_label(a->kind, false),
                 (unsigned long long)entries_total(&a->entries), more, packed, unpacked, (unsigned)w.selected.count);
    }
}

static void draw_the_foot(void) {
    const struct face f = face();
    struct canvas_rect at = layout_foot(&w.l);
    char line[NOTE_MAX + 160];
    foot_words(line, sizeof line);
    face_text(&f, at.x + 4, at.y + 17, at.w - 8, line, look_grey());
}

/* Everything under the tab; the sheet over the list, and the menu with its open list last, over the rest. */
static void draw(void) {
    const struct face f = face();
    struct canvas_rect body = {0, UI_CONTENT_TOP, w.l.w, w.l.h - UI_CONTENT_TOP};
    do {
        ui_draw_begin(w.ui, &w.win);
        canvas_fill(&w.win.canvas, body, UI_PAPER);
        draw_the_buttons();
        draw_the_path();
        draw_the_titles();
        draw_the_rows();
        draw_the_foot();
        if (w.sheet) {
            face_sheet(&f, layout_sheet(&w.l, false), w.flow, false);
        }
        ui_menu_draw(&w.menu, &w.win.canvas);
    } while (!ui_draw_end(w.ui, &w.win));
    ui_damage(w.ui, &w.win, body);
    flow_progress(w.flow, w.progress, sizeof w.progress);
    w.stale = false;
}

/* ── what the menu and the buttons do ──────────────────────────────────── */

/* The folder a path is in becomes where the chooser starts next time. */
static void remember_the_folder_of(const char *path) {
    char folder[OUT_PATH_MAX], name[OUT_NAME_MAX];
    if (out_split(path, folder, sizeof folder, name, sizeof name)) {
        snprintf(w.home, sizeof w.home, "%s", folder);
    }
}

/* An archive's listing started; the sheet shows it being read. */
static void open_the_archive(const char *path) {
    tree_free(&w.tree);
    tree_init(&w.tree);
    selection_free(&w.selected);
    w.note[0] = '\0', w.scroll = 0;
    (void)flow_open(w.flow, &w.archive, path);
    w.opening = true, w.sheet = true, w.stale = true;
    remember_the_folder_of(path);
}

static void ask_for_an_archive(void) {
    char path[OUT_PATH_MAX];
    if (chooser_open(w.home, path, sizeof path)) {
        open_the_archive(path);
    }
    w.buttons = 0; /* the release went to the chooser */
    w.stale = true;
}

/* The selected rows' names in the archive as a list the flow takes over. NULL, with *count 0, without memory or selection. */
static char **selected_names(size_t *count) {
    char **names = w.selected.count != 0 ? calloc(w.selected.count, sizeof *names) : NULL;
    char path[TREE_PATH_MAX];
    *count = 0;
    for (uint32_t row = 0; names != NULL && row < w.tree.rows; row++) {
        if (selection_has(&w.selected, row) && tree_path(&w.tree, row, path, sizeof path)) {
            names[*count] = strdup(path);
            *count += names[*count] != NULL ? 1u : 0u;
        }
    }
    return names;
}

/* A folder is asked for, and everything, or what is selected, is extracted into it. */
static void extract(bool only_selected) {
    char folder[OUT_PATH_MAX];
    char **names = NULL;
    size_t count = 0;
    if (!w.archive.listed || (only_selected && w.selected.count == 0)) {
        note("%s", w.archive.listed ? "Nothing is selected" : "No archive is open");
        return;
    }
    if (chooser_folder(w.home, folder, sizeof folder) && place_is_folder(folder)) {
        names = only_selected ? selected_names(&count) : NULL;
        w.note[0] = '\0';
        (void)flow_extract(w.flow, &w.archive, folder, NULL, names, count);
        w.opening = false, w.sheet = true;
    }
    w.buttons = 0;
    w.stale = true;
}

/* Where the new archive goes, asked for with `name`.zip offered. A name
 * typed without an archive's suffix gets ".zip". False when the chooser
 * was closed, or the name is taken: nothing is ever written over. */
static bool ask_where_to_save(const char *folder, const char *name, char *out, size_t room) {
    char offered[OUT_NAME_MAX + 8], chosen[OUT_PATH_MAX];
    struct stat st;
    snprintf(offered, sizeof offered, "%s.zip", name);
    if (!chooser_save(folder, offered, chosen, sizeof chosen)) {
        return false;
    }
    snprintf(out, room, "%s%s", chosen, kind_suffix_length(chosen) != 0 ? "" : ".zip");
    if (lstat(out, &st) == 0) {
        note("%s is there already: nothing was written over", out);
        return false;
    }
    return true;
}

/* A file or a folder is asked for, then where to save, and an archive is made of it. */
static void new_archive(bool of_a_folder) {
    char path[OUT_PATH_MAX], folder[OUT_PATH_MAX], name[OUT_NAME_MAX], out[OUT_PATH_MAX + 8];
    const char *names[1] = {name};
    bool chosen = of_a_folder ? chooser_folder(w.home, path, sizeof path) : chooser_open(w.home, path, sizeof path);
    if (chosen && out_split(path, folder, sizeof folder, name, sizeof name) && ask_where_to_save(folder, name, out, sizeof out)) {
        (void)flow_pack(w.flow, out, folder, names, 1);
        w.opening = false, w.sheet = true;
        remember_the_folder_of(path);
    }
    w.buttons = 0;
    w.stale = true;
}

static void on_menu(uint32_t id) {
    switch (id) {
    case ID_OPEN:
        ask_for_an_archive();
        break;
    case ID_NEW_FROM_FILE:
    case ID_NEW_FROM_FOLDER:
        new_archive(id == ID_NEW_FROM_FOLDER);
        break;
    case ID_EXTRACT_ALL:
    case ID_EXTRACT_SELECTED:
        extract(id == ID_EXTRACT_SELECTED);
        break;
    case ID_CLOSE:
        w.closing = true;
        break;
    default:
        sort_by((enum tree_sort)(id - ID_BY_NAME));
        break;
    }
}

static void on_button(int32_t which) {
    static const uint32_t ids[LAYOUT_BUTTONS] = {ID_OPEN, ID_EXTRACT_ALL, ID_EXTRACT_SELECTED};
    on_menu(ids[which]);
}

/* ── events ────────────────────────────────────────────────────────────── */

/* A press on a row of the list. Twice in a short while on a folder goes
 * in, on the first row goes up; once selects, as Control and Shift say. */
static void on_row(int32_t shown) {
    int32_t row = shown - up_rows();
    double at = now();
    bool twice = shown == w.clicked && at - w.clicked_at < DOUBLE_CLICK;
    w.clicked = twice ? -1 : shown, w.clicked_at = at;
    w.stale = true;
    if (shown >= shown_rows()) {
        selection_none(&w.selected);
    } else if (row < 0) {
        twice ? go_up() : selection_none(&w.selected);
    } else if (twice && w.tree.row[row].type == ENTRY_DIR) {
        go_into((uint32_t)row);
    } else {
        selection_click(&w.selected, (uint32_t)row, w.control, w.shift);
    }
}

/* The button going down somewhere that is not the menu's or the sheet's. */
static void on_press(int32_t x, int32_t y) {
    int32_t button = layout_button_at(&w.l, x, y), column = layout_column_at(&w.l, x, y);
    int32_t row = layout_row_at(&w.l, x, y, w.scroll);
    if (button >= 0) {
        on_button(button);
    } else if (column >= 0 && w.archive.listed) {
        sort_by((enum tree_sort)column);
    } else if (row >= 0 && w.archive.listed) {
        on_row(row);
    }
}

static void on_wheel(bool down) {
    w.scroll = layout_scroll(&w.l, shown_rows(), w.scroll + (down ? WHEEL_ROWS : -WHEEL_ROWS));
    w.stale = true;
}

/* The pointer is the menu's first, then the sheet's while it shows; what is left goes to the buttons and the list. */
static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~w.buttons;
    struct ui_menu_result m = ui_menu_pointer(&w.menu, ev->x, ev->y, ev->buttons);
    w.buttons = ev->buttons;
    if (m.taken || m.changed) {
        w.stale = true;
        if (m.chosen != 0 && !w.sheet) {
            on_menu(m.chosen);
        }
    } else if (w.sheet) {
        if ((fresh & BUTTON_LEFT) != 0 && face_sheet_press(w.flow, layout_sheet(&w.l, false), ev->x, ev->y)) {
            w.sheet = false;
        }
        w.stale = true;
    } else if ((fresh & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        on_wheel((fresh & WHEEL_DOWN) != 0);
    } else if ((fresh & BUTTON_LEFT) != 0) {
        on_press(ev->x, ev->y);
    }
}

/* Up and Down move a single selection through the rows and keep it in sight. */
static void move_the_selection(int32_t by) {
    int32_t row = w.selected.count != 0 ? (int32_t)w.selected.anchor + by : 0;
    if (w.tree.rows == 0) {
        return;
    }
    row = row < 0 ? 0 : row >= (int32_t)w.tree.rows ? (int32_t)w.tree.rows - 1 : row;
    selection_click(&w.selected, (uint32_t)row, false, false);
    w.scroll = layout_scroll_to(&w.l, shown_rows(), w.scroll, row + up_rows());
    w.stale = true;
}

/* A key with Control held: A selects all, O opens, E extracts everything. */
static void on_shortcut(uint32_t keysym) {
    uint32_t key = keysym >= 'A' && keysym <= 'Z' ? keysym - 'A' + 'a' : keysym;
    if (key == 'a') {
        selection_all(&w.selected);
        w.stale = true;
    } else if (key == 'o') {
        ask_for_an_archive();
    } else if (key == 'e') {
        extract(false);
    }
}

/* Escape with the sheet showing: a tool is cancelled, a question answered with no, last words put away. */
static void escape_the_sheet(void) {
    if (w.flow->stage == FLOW_ENDED || w.flow->stage == FLOW_IDLE) {
        w.sheet = false;
    } else {
        flow_cancel(w.flow);
    }
    w.stale = true;
}

/* A key going down, with no menu open and no sheet showing. */
static void on_list_key(uint32_t keysym) {
    bool one = w.selected.count == 1 && w.selected.anchor < w.tree.rows && selection_has(&w.selected, w.selected.anchor);
    if (w.control) {
        on_shortcut(keysym);
    } else if (keysym == KEY_BACKSPACE) {
        go_up();
    } else if ((keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER) && one) {
        go_into(w.selected.anchor);
    } else if (keysym == KEY_UP || keysym == KEY_DOWN) {
        move_the_selection(keysym == KEY_UP ? -1 : 1);
    }
}

/* The keyboard: which Control and Shift keys are held is kept; a key going down is the menu's, the sheet's or the list's. */
static void on_key(const struct window_event *ev) {
    if (ev->keysym == KEY_CONTROL_L || ev->keysym == KEY_CONTROL_R) {
        w.control = ev->down != 0;
    } else if (ev->keysym == KEY_SHIFT_L || ev->keysym == KEY_SHIFT_R) {
        w.shift = ev->down != 0;
    } else if (ev->down == 0) {
        return;
    } else if (ui_menu_is_open(&w.menu)) {
        if (ev->keysym == KEY_ESCAPE) {
            ui_menu_close(&w.menu);
            w.stale = true;
        }
    } else if (w.sheet) {
        if (ev->keysym == KEY_ESCAPE) {
            escape_the_sheet();
        }
    } else {
        on_list_key(ev->keysym);
    }
}

/* The desktop asks for another size: the window is made so, when it is not too small. */
static void take_size(int32_t width, int32_t height) {
    struct layout asked = layout_of(width, height);
    if (asked.w != width || asked.h != height || ui_window_resize(w.ui, &w.win, width, height) != 0) {
        return;
    }
    w.l = asked;
    w.scroll = layout_scroll(&w.l, shown_rows(), w.scroll);
    w.stale = true;
}

static void on_event(const struct window_event *ev) {
    if (ev->kind == EV_POINTER) {
        on_pointer(ev);
    } else if (ev->kind == EV_KEY) {
        on_key(ev);
    } else if (ev->kind == EV_CONFIGURE) {
        take_size(ev->x, ev->y);
    } else if (ev->kind == EV_LOOK) {
        w.stale = true; /* light or dark changed */
    }
}

/* The flow ended. An archive that opened shows its top folder and no
 * sheet; anything with words to read keeps the sheet until it is put away. */
static void on_the_end(void) {
    if (w.opening && w.flow->end == FLOW_WELL) {
        (void)tree_show(&w.tree, &w.archive.entries, "");
        folder_changed();
        if (w.archive.refused != 0) {
            note("%u lines of the listing could not be read and are not shown", (unsigned)w.archive.refused);
        }
    }
    w.sheet = w.flow->lines != 0;
    w.opening = false, w.stale = true;
}

/* The running tool is given up to `timeout_ms`; the window is drawn again when what the sheet says changed. */
static void work(int timeout_ms) {
    char progress[FLOW_LINE];
    struct timespec t;
    bool was_asking = w.flow->stage == FLOW_ASKING;
    if (flow_poll(w.flow, timeout_ms)) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        flow_progress(w.flow, progress, sizeof progress);
        w.stale = w.stale || strcmp(progress, w.progress) != 0 || w.tick != t.tv_sec * 2 + t.tv_nsec / 500000000L;
        w.tick = t.tv_sec * 2 + t.tv_nsec / 500000000L;
    } else if (w.flow->stage == FLOW_ENDED) {
        on_the_end();
    } else {
        w.stale = w.stale || (w.flow->stage == FLOW_ASKING) != was_asking;
    }
}

/* Events are taken while they come; between them a running tool is moved on, and the window drawn when it is stale. */
static void run(void) {
    struct window_event ev;
    while (!w.closing) {
        bool busy = flow_busy(w.flow);
        int got = ui_next_event(w.ui, &ev, busy || w.stale ? 0 : IDLE_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
        if (busy) {
            work(got == 1 ? 0 : WORK_MS); /* the tool is read even while events keep coming */
        }
        if (got == 0 && w.stale) {
            draw();
        }
    }
}

int window_run(const struct window_start *start) {
    memset(&w, 0, sizeof w);
    w.ui = start->ui, w.font = start->font, w.flow = start->flow;
    w.l = layout_of(LAYOUT_W, LAYOUT_H), w.clicked = -1;
    snprintf(w.home, sizeof w.home, "%s", start->home);
    archive_init(&w.archive);
    tree_init(&w.tree);
    if (ui_window_open(w.ui, &w.win, w.l.w, w.l.h, "Archives") != 0) {
        return 1;
    }
    ui_window_resizable(w.ui, &w.win);
    ui_menu_init(&w.menu, w.font, UI_CONTENT_TOP, titles, 2);
    if (start->open != NULL) {
        open_the_archive(start->open);
    }
    draw();
    run();
    flow_free(w.flow);
    archive_free(&w.archive);
    tree_free(&w.tree);
    selection_free(&w.selected);
    ui_window_close(w.ui, &w.win);
    return 0;
}
