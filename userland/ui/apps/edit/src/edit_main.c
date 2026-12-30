/* rio-edit — Text Editor (plan E4.12): a plain text editor of the toolkit
 * that understands Markdown. The text on the page is always exactly the
 * file's characters; in a Markdown file its structure is shown in place
 * (headings larger, strong text bold, code in the monospaced face, the marks
 * themselves dimmed), and nothing is hidden or moved.
 *
 * This file is the window: what the keys, the pointer and the menus do.
 * The text and its history are editor.h, the page is view.h, the picture
 * is paint.h, the disk is file.h.
 *
 *   rio-edit [file]
 *   rio-edit -version */
#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "canvas.h"
#include "chooser.h"
#include "clipboard.h"
#include "cursor.h"
#include "editor.h"
#include "endings.h"
#include "faces.h"
#include "file.h"
#include "keys.h"
#include "names.h"
#include "paint.h"
#include "sheet.h"
#include "ui.h"
#include "ui_menu.h"
#include "ui_popup.h"
#include "utf8.h"
#include "view.h"
#include "window_ask.h"

#ifndef RIO_VERSION
#define RIO_VERSION "0.0"
#endif
#ifndef RIO_BUILD
#define RIO_BUILD 0 /* not a stamped build */
#endif

#define WIN_W 760
#define WIN_H 560
#define WIN_W_MIN 360
#define WIN_H_MIN 240
#define LEFT_BUTTON 1u
#define RIGHT_BUTTON 4u
#define WHEEL_UP 8u /* the pointer's wheel, as buttons 4 and 5 */
#define WHEEL_DOWN 16u
#define WHEEL_ROWS 3
#define DOUBLE_CLICK_MS 400
#define DOUBLE_CLICK_REACH 4 /* pixels a second press may be from the first */
#define WAIT_MS 500
#define HOME_FOLDER "/root"

typedef void (*command)(void);

enum intent { INTENT_NONE, INTENT_NEW, INTENT_OPEN, INTENT_CLOSE }; /* what waits for the sheet's answer */
enum drag { DRAG_NONE, DRAG_TEXT, DRAG_THUMB };
enum { ID_NEW = 1, ID_OPEN, ID_SAVE, ID_SAVE_AS, ID_CLOSE, ID_UNDO, ID_REDO, ID_CUT, ID_COPY, ID_PASTE, ID_SELECT_ALL, ID_MARKDOWN, IDS };

static struct {
    struct ui ui;
    struct ui_window win;
    struct faces faces;
    struct editor ed;
    struct view view;
    char path[NAMES_PATH]; /* the file's, or empty for a text with no name yet */
    enum endings endings;
    bool markdown;         /* its structure is shown */
    int32_t scroll;
    float column_x;        /* where on the page up and down keep the caret */
    bool column_kept, column_was_kept;
    bool control, shift;   /* held */
    uint32_t buttons;      /* the pointer's, at the last event */
    enum drag drag;
    int32_t grip;          /* where on the thumb it is held */
    int64_t pressed_ms;    /* the last press in the text, for a double click */
    int32_t pressed_x, pressed_y;
    struct ui_menu menu;
    struct ui_popup popup;
    enum intent asked;     /* not INTENT_NONE: the sheet is up */
    bool all_changed;      /* the next drawing is of everything */
    bool closing;
    char note[160];        /* what the status line says at its right */
    char title[NAMES_TITLE];
    enum window_pointer pointer;
    struct clipboard_area *clipboard;
} s;

static struct ui_menu_item file_items[] = {{"New", ID_NEW, false},         {"Open...", ID_OPEN, false}, {"Save", ID_SAVE, false},
                                           {"Save as...", ID_SAVE_AS, false}, {NULL, 0, false},            {"Close", ID_CLOSE, false}};
static struct ui_menu_item edit_items[] = {{"Undo", ID_UNDO, false}, {"Redo", ID_REDO, false},   {NULL, 0, false},
                                           {"Cut", ID_CUT, false},   {"Copy", ID_COPY, false},   {"Paste", ID_PASTE, false},
                                           {NULL, 0, false},         {"Select all", ID_SELECT_ALL, false}};
static struct ui_menu_item view_items[] = {{"Markdown styling", ID_MARKDOWN, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 6}, {"Edit", edit_items, 8}, {"View", view_items, 1}};
static const struct ui_popup_item popup_items[] = {{"Cut", ID_CUT, false, NULL, 0},   {"Copy", ID_COPY, false, NULL, 0},
                                                   {"Paste", ID_PASTE, false, NULL, 0}, {NULL, 0, false, NULL, 0},
                                                   {"Select all", ID_SELECT_ALL, false, NULL, 0}};

/* ── what is shown ─────────────────────────────────────────────────────── */

static struct paint_scene scene(void) {
    return (struct paint_scene){.window = &s.win.canvas, .faces = &s.faces, .view = &s.view, .editor = &s.ed, .scroll = s.scroll};
}

static struct paint_layout layout(void) {
    return paint_layout(s.win.canvas.width, s.win.canvas.height);
}

/* What the status line says at its right, until the next thing done. */
static void say(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(s.note, sizeof s.note, format, arguments);
    va_end(arguments);
}

/* The status line's facts: where the caret is, how many lines, whether Markdown is shown, the line ends. */
static void status_facts(char *facts, size_t room) {
    const struct buffer *text = &s.ed.text;
    snprintf(facts, room, "Line %u, Column %u     %u lines     Markdown %s     %s", buffer_line_of(text, s.ed.caret) + 1u,
             cursor_column(text, s.ed.caret) + 1u, text->lines, s.markdown ? "on" : "off", endings_name(s.endings));
}

/* The sheet, the menu and the right-click menu: whatever of them is up, over the text. */
static void draw_what_lies_over(const struct paint_scene *now) {
    char question[96];
    if (s.asked != INTENT_NONE) {
        snprintf(question, sizeof question, "Save the changes to %.48s?", s.path[0] != '\0' ? names_leaf(s.path) : NAMES_UNTITLED);
        paint_sheet(now, question, "They are lost if they are not saved.");
    }
    ui_menu_draw(&s.menu, &s.win.canvas);
    if (s.popup.open) {
        ui_popup_draw(&s.popup, &s.win.canvas);
    }
}

/* All of the window's content drawn, and said as a list where the desktop takes one (ui_draw_begin). */
static void draw_everything(void) {
    struct paint_scene now = scene();
    struct canvas_rect body = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height - UI_CONTENT_TOP};
    char facts[160];
    status_facts(facts, sizeof facts);
    view_items[0].checked = s.markdown;
    s.all_changed = false;
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        paint_text(&now, s.scroll, s.scroll + layout().text.h);
        paint_scrollbar(&now);
        paint_status(&now, facts, s.note);
        draw_what_lies_over(&now);
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* Only the page's rows `from` up to `to` drawn again, and the status line:
 * what typing changes. Where the content is said as a list, or something
 * lies over the text, a part cannot be drawn alone, and everything is. */
static void draw_rows(int32_t from, int32_t to) {
    struct paint_scene now = scene();
    struct paint_layout l = layout();
    char facts[160];
    if (s.ui.says != 0 || s.asked != INTENT_NONE || ui_menu_is_open(&s.menu) || s.popup.open) {
        draw_everything();
        return;
    }
    status_facts(facts, sizeof facts);
    paint_text(&now, from, to);
    paint_status(&now, facts, s.note);
    ui_damage(&s.ui, &s.win, (struct canvas_rect){l.text.x, l.text.y + from - s.scroll, l.text.w, to - from});
    ui_damage(&s.ui, &s.win, l.status);
}

/* The window's title follows the file's name and whether there are unsaved changes. */
static void refresh_title(void) {
    char title[NAMES_TITLE];
    names_title(s.path, editor_modified(&s.ed), title);
    if (strcmp(title, s.title) != 0) {
        strcpy(s.title, title);
        window_ask_title(&s.ui, &s.win, title);
    }
}

/* The page scrolled no further than it goes. */
static int32_t scroll_within(int32_t scroll) {
    struct paint_scene now = scene();
    struct scrollbar bar = paint_scrollbar_of(&now);
    return scrollbar_clamp(&bar, scroll);
}

/* The page scrolled so that the caret's row shows. */
static void show_the_caret(void) {
    struct view_place place = view_place(&s.view, s.ed.caret);
    int32_t shown = layout().text.h;
    if (place.y < s.scroll) {
        s.scroll = place.y;
    } else if (place.y + place.height > s.scroll + shown) {
        s.scroll = place.y + place.height - shown;
    }
    s.scroll = scroll_within(s.scroll);
}

/* ── one thing done ────────────────────────────────────────────────────── */

/* How the page stood before something was done: what is compared after, to draw no more than changed. */
struct moment {
    int32_t height, scroll;
    int32_t caret_from, caret_to; /* the caret's row */
    bool selected;
};

static struct moment moment_now(void) {
    struct view_place place = view_place(&s.view, s.ed.caret);
    uint32_t from, to;
    return (struct moment){.height = view_height(&s.view), .scroll = s.scroll, .caret_from = place.y,
                           .caret_to = place.y + place.height, .selected = editor_selection(&s.ed, &from, &to)};
}

/* Before anything is done: the last note is taken down, and the column up and down keep is let go unless this keeps it. */
static struct moment begin(void) {
    s.note[0] = '\0';
    s.column_was_kept = s.column_kept;
    s.column_kept = false;
    return moment_now();
}

static int32_t least(int32_t a, int32_t b, int32_t c) {
    int32_t ab = a < b ? a : b;
    return ab < c ? ab : c;
}

static int32_t most(int32_t a, int32_t b, int32_t c) {
    int32_t ab = a > b ? a : b;
    return ab > c ? ab : c;
}

/* The lines that changed laid out again. A change whose layout finds no
 * memory is taken back, so that the page and the text stay one; when even
 * that cannot be laid out there is nothing left to show the text with. */
static void lay_out_the_change(int32_t *from, int32_t *to) {
    if (view_refresh(&s.view, from, to)) {
        return;
    }
    (void)editor_undo(&s.ed);
    say("There is not enough memory for that.");
    if (!view_refresh(&s.view, from, to)) {
        fprintf(stderr, "rio-edit: no memory\n");
        exit(1);
    }
}

/* After something was done: the page laid out and scrolled to the caret,
 * and drawn: only the rows that changed when the page is otherwise as it
 * was, else all of it. */
static void settle(struct moment before) {
    int32_t from = 0, to = 0;
    struct moment now;
    lay_out_the_change(&from, &to);
    show_the_caret();
    refresh_title();
    now = moment_now();
    if (s.all_changed || now.height != before.height || now.scroll != before.scroll || now.selected || before.selected) {
        draw_everything();
        return;
    }
    if (from == to) {
        from = now.caret_from, to = now.caret_to;
    }
    draw_rows(least(from, before.caret_from, now.caret_from), most(to, before.caret_to, now.caret_to));
}

static void run(command what) {
    struct moment before = begin();
    what();
    settle(before);
}

/* ── moving ────────────────────────────────────────────────────────────── */

static void go(uint32_t at) {
    editor_go(&s.ed, at, s.shift);
}

static void do_left(void) {
    go(editor_target(&s.ed, s.control ? MOVE_WORD_LEFT : MOVE_LEFT, s.shift));
}

static void do_right(void) {
    go(editor_target(&s.ed, s.control ? MOVE_WORD_RIGHT : MOVE_RIGHT, s.shift));
}

static void do_home(void) {
    go(s.control ? editor_target(&s.ed, MOVE_TEXT_START, s.shift) : view_row_start(&s.view, s.ed.caret));
}

static void do_end(void) {
    go(s.control ? editor_target(&s.ed, MOVE_TEXT_END, s.shift) : view_row_end(&s.view, s.ed.caret));
}

/* The caret taken to the row `down` pixels under its own row's top (above
 * it when negative), at the column it had when it first went up or down.
 * Past the page's ends it goes to the text's. */
static void move_rows(int32_t down) {
    struct view_place place = view_place(&s.view, s.ed.caret);
    int32_t y = place.y + down;
    s.column_x = s.column_was_kept ? s.column_x : place.x;
    s.column_kept = true;
    if (y < 0) {
        go(0);
    } else if (y >= view_height(&s.view)) {
        go(s.ed.text.length);
    } else {
        go(view_at(&s.view, s.column_x, y));
    }
}

static void do_up(void) {
    move_rows(-1);
}

static void do_down(void) {
    move_rows(view_place(&s.view, s.ed.caret).height);
}

static void do_page_up(void) {
    move_rows(-layout().text.h);
}

static void do_page_down(void) {
    move_rows(layout().text.h);
}

/* ── changing the text ─────────────────────────────────────────────────── */

/* Says so when the editor refused text because the text would grow too long. */
static void note_if_refused(bool taken) {
    if (!taken) {
        say("The text cannot grow past 16 MiB.");
    }
}

static void do_return(void) {
    note_if_refused(editor_put(&s.ed, "\n", 1));
}

static void do_tab(void) {
    note_if_refused(editor_type(&s.ed, "\t", 1));
}

static void do_backspace(void) {
    (void)editor_erase(&s.ed, false);
}

static void do_delete(void) {
    (void)editor_erase(&s.ed, true);
}

static void do_undo(void) {
    if (!(s.shift ? editor_redo(&s.ed) : editor_undo(&s.ed))) {
        say(s.shift ? "Nothing to do again." : "Nothing to undo.");
    }
}

static void do_redo(void) {
    if (!editor_redo(&s.ed)) {
        say("Nothing to do again.");
    }
}

static void do_select_all(void) {
    editor_select_all(&s.ed);
}

/* The selection put on the desktop's clipboard, whole or not at all; false when it was not. */
static bool copy_the_selection(void) {
    uint32_t n = 0;
    char *text = editor_selected(&s.ed, &n);
    bool whole = text != NULL && s.clipboard != NULL && n <= CLIPBOARD_TEXT_MAX;
    if (whole) {
        clipboard_put(s.clipboard, text, n);
    } else if (text != NULL) {
        say(s.clipboard == NULL ? "There is no clipboard to copy to." : "More is selected than the clipboard holds (64 KiB).");
    }
    free(text);
    return whole;
}

static void do_copy(void) {
    (void)copy_the_selection();
}

/* Cut takes out only what the clipboard took whole. */
static void do_cut(void) {
    if (copy_the_selection()) {
        (void)editor_erase(&s.ed, false);
    }
}

/* The clipboard's text put in at the caret. It is another program's word:
 * taken only when it is UTF-8 text, its line ends made the editor's. */
static void do_paste(void) {
    char *text = malloc(CLIPBOARD_TEXT_MAX);
    uint32_t n = text != NULL && s.clipboard != NULL ? clipboard_take(s.clipboard, text, CLIPBOARD_TEXT_MAX, NULL) : 0;
    if (n != 0 && (utf8_has_nul(text, n) || !utf8_valid(text, n))) {
        say("What the clipboard holds is not text.");
    } else if (n != 0) {
        note_if_refused(editor_put(&s.ed, text, (uint32_t)endings_to_lf(text, n)));
    }
    free(text);
}

/* ── the file ──────────────────────────────────────────────────────────── */

static const char *home(void) {
    const char *folder = getenv("HOME");
    return folder != NULL && folder[0] == '/' ? folder : HOME_FOLDER;
}

/* Why a file was not read or written, in the status line. */
static void say_result(const char *what, enum file_result r) {
    say("%s: %s.", what, r == FILE_FAILED ? strerror(errno) : file_said(r));
}

/* The editor's text replaced by `n` bytes, nothing to undo, the page at its
 * top. False when there was no memory for them: the text is then empty. */
static bool take_text(const char *text, uint32_t n) {
    bool taken;
    editor_free(&s.ed);
    taken = editor_init(&s.ed, text, n);
    if (!taken && !editor_init(&s.ed, NULL, 0)) {
        fprintf(stderr, "rio-edit: no memory\n");
        exit(1);
    }
    s.scroll = 0, s.all_changed = true;
    view_shape(&s.view, s.view.width, s.markdown);
    return taken;
}

static void new_text(void) {
    s.path[0] = '\0';
    s.endings = ENDINGS_LF, s.markdown = false;
    (void)take_text(NULL, 0);
}

/* The file opened in place of the text; a file that is refused leaves the text as it is, and the reason in the status line. */
static enum file_result open_file(const char *path) {
    struct file_text t = {0};
    enum file_result r = file_read(path, &t);
    if (r != FILE_OK) {
        say_result("Not opened", r);
        return r;
    }
    snprintf(s.path, sizeof s.path, "%s", path);
    s.endings = t.endings, s.markdown = names_is_markdown(path);
    if (!take_text(t.text, t.n)) {
        say_result("Not opened", FILE_NO_MEMORY);
    }
    free(t.text);
    return r;
}

/* The text written to `path`; false, with the reason in the status line, when it could not be. */
static bool write_to(const char *path) {
    uint32_t n = s.ed.text.length;
    char *text = malloc((size_t)n + 1u);
    enum file_result r = text != NULL ? file_write(path, text, buffer_copy(&s.ed.text, 0, n, text), s.endings) : FILE_NO_MEMORY;
    free(text);
    if (r != FILE_OK) {
        say_result("Not saved", r);
        return false;
    }
    editor_saved(&s.ed);
    say("Saved %.80s", names_leaf(path));
    return true;
}

/* The text saved under a name asked for with Files' chooser; the name decides whether Markdown is shown. */
static bool save_as(void) {
    char folder[NAMES_PATH], path[NAMES_PATH];
    bool chosen;
    names_folder(s.path, home(), folder);
    chosen = chooser_save(folder, s.path[0] != '\0' ? names_leaf(s.path) : NAMES_UNTITLED ".txt", path, sizeof path);
    s.all_changed = true;
    if (!chosen || !write_to(path)) {
        return false;
    }
    snprintf(s.path, sizeof s.path, "%s", path);
    s.markdown = names_is_markdown(path);
    view_shape(&s.view, s.view.width, s.markdown);
    return true;
}

static bool save(void) {
    return s.path[0] != '\0' ? write_to(s.path) : save_as();
}

static void do_save(void) {
    (void)save();
}

static void do_save_as(void) {
    (void)save_as();
}

/* A file asked for with Files' chooser and opened. */
static void choose_and_open(void) {
    char folder[NAMES_PATH], path[NAMES_PATH];
    names_folder(s.path, home(), folder);
    s.all_changed = true;
    if (chooser_open(folder, path, sizeof path)) {
        (void)open_file(path);
    }
}

/* What was asked for done, the text that is there given up. */
static void carry_out(enum intent intent) {
    if (intent == INTENT_NEW) {
        new_text();
    } else if (intent == INTENT_OPEN) {
        choose_and_open();
    } else if (intent == INTENT_CLOSE) {
        s.closing = true;
    }
}

/* Something that gives up the text: done at once when nothing is unsaved, else the sheet asks first. */
static void ask_then(enum intent intent) {
    if (!editor_modified(&s.ed)) {
        carry_out(intent);
        return;
    }
    s.asked = intent, s.all_changed = true;
}

static void do_new(void) {
    ask_then(INTENT_NEW);
}

static void do_open(void) {
    ask_then(INTENT_OPEN);
}

static void do_close(void) {
    ask_then(INTENT_CLOSE);
}

static void do_markdown(void) {
    s.markdown = !s.markdown;
    s.all_changed = true;
    view_shape(&s.view, s.view.width, s.markdown);
}

/* The sheet answered: saved first, or not, and then what waited is done; or nothing is. */
static void answer(enum sheet_answer given) {
    enum intent intent = s.asked;
    struct moment before;
    if (given == SHEET_NO_ANSWER) {
        return;
    }
    before = begin();
    s.asked = INTENT_NONE, s.all_changed = true;
    if (given == SHEET_DISCARD || (given == SHEET_SAVE && save())) {
        carry_out(intent);
    }
    settle(before);
}

/* ── keys ──────────────────────────────────────────────────────────────── */

struct binding {
    uint32_t keysym;
    command what;
};

static const struct binding keys_alone[] = {
    {KEY_LEFT, do_left},       {KEY_RIGHT, do_right},         {KEY_UP, do_up},          {KEY_DOWN, do_down},     {KEY_HOME, do_home},
    {KEY_END, do_end},         {KEY_PAGE_UP, do_page_up},     {KEY_PAGE_DOWN, do_page_down}, {KEY_RETURN, do_return}, {KEY_KEYPAD_ENTER, do_return},
    {KEY_TAB, do_tab},         {KEY_BACKSPACE, do_backspace}, {KEY_DELETE, do_delete},
};

static const struct binding keys_with_control[] = {
    {'a', do_select_all}, {'c', do_copy}, {'x', do_cut},  {'v', do_paste}, {'z', do_undo},
    {'y', do_redo},       {'s', do_save}, {'o', do_open}, {'n', do_new},   {'w', do_close},
};

/* What the menus' items do, by their number. */
static const command command_of_id[IDS] = {
    [ID_NEW] = do_new,   [ID_OPEN] = do_open, [ID_SAVE] = do_save,   [ID_SAVE_AS] = do_save_as, [ID_CLOSE] = do_close,           [ID_UNDO] = do_undo,
    [ID_REDO] = do_redo, [ID_CUT] = do_cut,   [ID_COPY] = do_copy,   [ID_PASTE] = do_paste,     [ID_SELECT_ALL] = do_select_all, [ID_MARKDOWN] = do_markdown,
};

/* The command a key is bound to in a table, or NULL. */
static command bound(const struct binding *table, size_t bindings, uint32_t keysym) {
    for (size_t i = 0; i < bindings; i++) {
        if (table[i].keysym == keysym) {
            return table[i].what;
        }
    }
    return NULL;
}

/* The command of a key going down, with Control held or not; NULL for a key that is none. */
static command command_of_key(uint32_t keysym) {
    command with_control = s.control ? bound(keys_with_control, sizeof keys_with_control / sizeof keys_with_control[0], keys_lower(keysym)) : NULL;
    return with_control != NULL ? with_control : bound(keys_alone, sizeof keys_alone / sizeof keys_alone[0], keysym);
}

/* Whether the key is one that is held with others, noted as it goes. */
static bool is_modifier(const struct window_event *ev) {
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

/* The character a key types put in at the caret; a key that types none does nothing. */
static void type_key(uint32_t keysym) {
    char typed[4];
    uint32_t n = keys_text(keysym, typed);
    struct moment before;
    if (n == 0) {
        return;
    }
    before = begin();
    note_if_refused(editor_type(&s.ed, typed, n));
    settle(before);
}

/* Escape shuts whichever menu is open. */
static void shut_the_menus(void) {
    if (ui_menu_is_open(&s.menu) || s.popup.open) {
        ui_menu_close(&s.menu);
        ui_popup_close(&s.popup);
        draw_everything();
    }
}

static void on_key(const struct window_event *ev) {
    command what;
    if (is_modifier(ev) || ev->down == 0) {
        return;
    }
    if (s.asked != INTENT_NONE) {
        answer(sheet_answer_of_key(ev->keysym));
    } else if (ev->keysym == KEY_ESCAPE) {
        shut_the_menus();
    } else if ((what = command_of_key(ev->keysym)) != NULL) {
        run(what);
    } else if (!s.control) {
        type_key(ev->keysym);
    }
}

/* ── the pointer ───────────────────────────────────────────────────────── */

static int64_t milliseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static bool inside(struct canvas_rect r, int32_t x, int32_t y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The page scrolled to `scroll` (as far as it goes), and drawn if that moved it. */
static void scroll_to(int32_t scroll) {
    scroll = scroll_within(scroll);
    if (scroll != s.scroll) {
        s.scroll = scroll;
        draw_everything();
    }
}

/* A command chosen from a menu: everything is drawn after, since a menu lay over the text. */
static void choose(uint32_t id) {
    s.all_changed = true;
    if (id < IDS && command_of_id[id] != NULL) {
        run(command_of_id[id]);
    }
}

/* The position in the text under a point of the window. */
static uint32_t position_at(int32_t x, int32_t y) {
    struct paint_layout l = layout();
    return view_at(&s.view, (float)(x - l.text.x - PAINT_GUTTER), y - l.text.y + s.scroll);
}

/* Whether this press follows the last one soon enough and near enough to be a double click; it is remembered for the next. */
static bool is_double_click(const struct window_event *ev) {
    int64_t now = milliseconds();
    int32_t dx = ev->x - s.pressed_x, dy = ev->y - s.pressed_y;
    bool twice = now - s.pressed_ms <= DOUBLE_CLICK_MS && dx * dx + dy * dy <= DOUBLE_CLICK_REACH * DOUBLE_CLICK_REACH;
    s.pressed_ms = twice ? 0 : now; /* a third press begins anew */
    s.pressed_x = ev->x, s.pressed_y = ev->y;
    return twice;
}

/* A press in the text: the caret goes there (with Shift the selection reaches there), and a second press takes the word. */
static void press_in_the_text(const struct window_event *ev) {
    struct moment before = begin();
    uint32_t at = position_at(ev->x, ev->y);
    if (is_double_click(ev)) {
        editor_select_word(&s.ed, at);
    } else {
        editor_go(&s.ed, at, s.shift);
        s.drag = DRAG_TEXT;
    }
    settle(before);
}

/* A press on the scroll bar: the thumb is taken hold of; beside it the page goes a screen that way. */
static void press_on_the_bar(int32_t y) {
    struct paint_scene now = scene();
    struct scrollbar bar = paint_scrollbar_of(&now);
    int32_t thumb = layout().bar.y + scrollbar_thumb_at(&bar);
    if (y >= thumb && y < thumb + scrollbar_thumb_length(&bar)) {
        s.drag = DRAG_THUMB, s.grip = y - thumb;
    } else {
        scroll_to(s.scroll + (y < thumb ? -bar.shown : bar.shown));
    }
}

static void press(const struct window_event *ev) {
    struct paint_layout l = layout();
    if (inside(l.text, ev->x, ev->y)) {
        press_in_the_text(ev);
    } else if (ev->x >= l.bar.x && ev->y >= l.text.y && ev->y < l.text.y + l.text.h) {
        press_on_the_bar(ev->y);
    }
}

/* The pointer moved with the button held: the thumb follows it, or the selection reaches to where it is. */
static void drag(const struct window_event *ev) {
    struct paint_scene now = scene();
    struct scrollbar bar = paint_scrollbar_of(&now);
    uint32_t at = s.drag == DRAG_TEXT ? position_at(ev->x, ev->y) : s.ed.caret;
    struct moment before;
    if (s.drag == DRAG_THUMB) {
        scroll_to(scrollbar_scroll_for(&bar, ev->y - layout().bar.y - s.grip));
    } else if (at != s.ed.caret) {
        before = begin();
        editor_go(&s.ed, at, true);
        settle(before);
    }
}

static void turn_the_wheel(uint32_t buttons) {
    int32_t rows = (buttons & WHEEL_UP) != 0 ? -WHEEL_ROWS : WHEEL_ROWS;
    scroll_to(s.scroll + rows * style_row_height(NULL));
}

static void open_the_popup(const struct window_event *ev) {
    struct canvas_rect window = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height};
    ui_popup_open(&s.popup, &s.faces.ui, popup_items, sizeof popup_items / sizeof popup_items[0], window, ev->x, ev->y);
    draw_everything();
}

/* The event given to the right-click menu while it is open, then to the menu bar; true when one of them took it. */
static bool pointer_is_a_menus(const struct window_event *ev) {
    struct ui_popup_result p = {0};
    struct ui_menu_result m = {0};
    if (s.popup.open) {
        p = ui_popup_pointer(&s.popup, ev->x, ev->y, ev->buttons);
        s.menu.was_down = (ev->buttons & LEFT_BUTTON) != 0; /* the bar still follows the button: its next press must be one */
    } else {
        m = ui_menu_pointer(&s.menu, ev->x, ev->y, ev->buttons);
    }
    if (p.chosen != 0 || m.chosen != 0) {
        choose(p.chosen != 0 ? p.chosen : m.chosen);
    } else if (p.changed || m.changed) {
        draw_everything();
    }
    return p.taken || m.taken || p.changed || m.changed;
}

/* The pointer is the text beam over the text, the arrow over everything else and under anything that lies over the text. */
static void shape_the_pointer(const struct window_event *ev) {
    bool covered = s.asked != INTENT_NONE || ui_menu_is_open(&s.menu) || s.popup.open;
    enum window_pointer shape = !covered && inside(layout().text, ev->x, ev->y) ? POINTER_TEXT : POINTER_ARROW;
    if (shape != s.pointer) {
        s.pointer = shape;
        window_ask_pointer(&s.ui, &s.win, shape);
    }
}

/* A pointer event with nothing over the text: the wheel, a press, a drag. */
static void pointer_on_the_page(const struct window_event *ev, uint32_t fresh) {
    if ((fresh & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        turn_the_wheel(fresh);
    } else if ((fresh & RIGHT_BUTTON) != 0) {
        open_the_popup(ev);
    } else if ((fresh & LEFT_BUTTON) != 0) {
        press(ev);
    } else if ((ev->buttons & LEFT_BUTTON) != 0 && s.drag != DRAG_NONE) {
        drag(ev);
    } else if ((ev->buttons & LEFT_BUTTON) == 0) {
        s.drag = DRAG_NONE;
    }
}

/* The pointer is the sheet's while it is up, then a menu's, then the page's. */
static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~s.buttons;
    s.buttons = ev->buttons;
    if (s.asked != INTENT_NONE) {
        s.menu.was_down = (ev->buttons & LEFT_BUTTON) != 0;
        if ((fresh & LEFT_BUTTON) != 0) {
            answer(sheet_answer_at(sheet_card(s.win.canvas.width, s.win.canvas.height, UI_CONTENT_TOP), ev->x, ev->y));
        }
    } else if (!pointer_is_a_menus(ev)) {
        pointer_on_the_page(ev, fresh);
    }
    shape_the_pointer(ev);
}

/* ── the window ────────────────────────────────────────────────────────── */

/* The desktop asks for another size: taken when it is not too small, and the page laid out at its new width. */
static void take_size(int32_t width, int32_t height) {
    struct moment before;
    struct paint_layout l;
    if (width < WIN_W_MIN || height < WIN_H_MIN || ui_window_resize(&s.ui, &s.win, width, height) != 0) {
        return;
    }
    before = begin();
    l = layout();
    view_shape(&s.view, paint_page_width(&l), s.markdown);
    s.all_changed = true;
    settle(before);
}

static void on_event(const struct window_event *ev) {
    switch (ev->kind) {
    case EV_KEY: on_key(ev); break;
    case EV_POINTER: on_pointer(ev); break;
    case EV_CLOSE: run(do_close); break;
    case EV_CONFIGURE: take_size(ev->x, ev->y); break;
    case EV_LOOK: draw_everything(); break;
    default: break;
    }
}

/* Until the text is closed or the display server goes. */
static void serve(void) {
    struct window_event ev;
    while (!s.closing) {
        int got = ui_next_event(&s.ui, &ev, WAIT_MS);
        if (got < 0) {
            return;
        }
        if (got == 1) {
            on_event(&ev);
        }
    }
}

/* The file named when the program was started: opened, or, when there is none of that name yet, the name of a new text. */
static void open_at_start(const char *name) {
    char path[NAMES_PATH], here[NAMES_PATH];
    bool rooted = name[0] == '/' || getcwd(here, sizeof here) == NULL;
    int n = rooted ? snprintf(path, sizeof path, "%s", name) : snprintf(path, sizeof path, "%s/%s", here, name);
    if (n < 0 || (size_t)n >= sizeof path) {
        say("Not opened: the path is too long.");
    } else if (open_file(path) == FILE_MISSING) {
        snprintf(s.path, sizeof s.path, "%s", path);
        s.markdown = names_is_markdown(path);
        view_shape(&s.view, s.view.width, s.markdown);
        say("A new file: it is made when it is saved.");
    }
}

/* The fonts, an empty text and its page, before there is a window. */
static bool make_ready(void) {
    struct paint_layout l = paint_layout(WIN_W, WIN_H);
    const char *missing = "";
    if (!faces_load(&s.faces, &missing)) {
        fprintf(stderr, "rio-edit: no font %s\n", missing);
        return false;
    }
    if (!editor_init(&s.ed, NULL, 0) || !view_init(&s.view, &s.ed.text, faces_measure, &s.faces, paint_page_width(&l), false)) {
        fprintf(stderr, "rio-edit: no memory\n");
        return false;
    }
    return true;
}

static bool open_the_window(void) {
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Text Editor") != 0) {
        fprintf(stderr, "rio-edit: %s\n", strerror(errno));
        return false;
    }
    ui_window_resizable(&s.ui, &s.win);
    ui_menu_init(&s.menu, &s.faces.ui, UI_CONTENT_TOP, titles, sizeof titles / sizeof titles[0]);
    s.clipboard = clipboard_open();
    return true;
}

int main(int argc, char **argv) {
    struct moment before;
    if (argc > 1 && strcmp(argv[1], "-version") == 0) {
        printf("rio-edit %s.%ld\n", RIO_VERSION, (long)RIO_BUILD);
        return 0;
    }
    if (!make_ready() || !open_the_window()) {
        return 1;
    }
    (void)view_refresh(&s.view, NULL, NULL);
    before = begin();
    if (argc > 1) {
        open_at_start(argv[1]);
    }
    s.all_changed = true;
    settle(before);
    serve();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
