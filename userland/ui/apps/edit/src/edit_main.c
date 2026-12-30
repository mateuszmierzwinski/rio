/* rio-edit — Notepad (plan E4.12, P1.7): RIO's text editor. Plain text
 * files in one monospaced font, with line numbers, word wrap as a choice,
 * and the words of Markdown, HTML, CSS and some programming languages in
 * colours; nothing is hidden, moved or made larger (but for a Markdown
 * file when its preview styling is asked for).
 *
 * This file is the window: what the keys, the pointer and the menus do.
 * The text and its history are editor.h, the page is view.h, the colours
 * are syntax.h, the picture is paint.h, the disk is file.h.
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

#include "bracket.h"
#include "canvas.h"
#include "chooser.h"
#include "clipboard.h"
#include "cursor.h"
#include "editor.h"
#include "endings.h"
#include "faces.h"
#include "field.h"
#include "file.h"
#include "find.h"
#include "findbar.h"
#include "gutter.h"
#include "keys.h"
#include "lines.h"
#include "names.h"
#include "paint.h"
#include "settings.h"
#include "sheet.h"
#include "status.h"
#include "syntax.h"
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
#define WHEEL_COLUMNS 8     /* characters the wheel moves the page sideways, with Shift */
#define SIDE_MARGIN 48      /* pixels kept between the caret and the page's right edge when lines are not wrapped */
#define DOUBLE_CLICK_MS 400
#define DOUBLE_CLICK_REACH 4 /* pixels a second press may be from the first */
#define WAIT_MS 500
#define HOME_FOLDER "/root"
#define VIEW_MENU 2u /* the View title's place in the bar */

typedef void (*command)(void);

enum intent { INTENT_NONE, INTENT_NEW, INTENT_OPEN, INTENT_CLOSE }; /* what waits for the sheet's answer */
enum drag { DRAG_NONE, DRAG_TEXT, DRAG_THUMB, DRAG_LINES };
enum {
    ID_NEW = 1, ID_OPEN, ID_SAVE, ID_SAVE_AS, ID_CLOSE, ID_UNDO, ID_REDO, ID_CUT, ID_COPY, ID_PASTE, ID_SELECT_ALL,
    ID_FIND, ID_FIND_NEXT, ID_FIND_PREVIOUS, ID_REPLACE, ID_GOTO, ID_DUPLICATE,
    ID_NUMBERS, ID_WRAP, ID_SPACES, ID_PREVIEW, ID_LANGUAGE_LIST, IDS,
    ID_LANGUAGE = 100, /* and the LANGUAGES numbers after it: a language chosen from the list */
};

static struct {
    struct ui ui;
    struct ui_window win;
    struct faces faces;
    struct editor ed;
    struct view view;
    char path[NAMES_PATH]; /* the file's, or empty for a text with no name yet */
    enum endings endings;
    enum syn_language language; /* the colours: by the file's name, or chosen */
    uint32_t language_wanted;   /* the one just chosen from the list */
    struct settings set;        /* what is kept between runs */
    char settings_path[SETTINGS_PATH];
    int32_t scroll, sideways;
    float column_x;        /* where on the page up and down keep the caret */
    bool column_kept, column_was_kept;
    bool control, shift;   /* held */
    uint32_t buttons;      /* the pointer's, at the last event */
    enum drag drag;
    int32_t grip;          /* where on the thumb it is held */
    uint32_t drag_line, drag_reached; /* the line a drag down the numbers began in, and the one it reached */
    int64_t pressed_ms;    /* the last press in the text, for a double click */
    int32_t pressed_x, pressed_y;
    struct ui_menu menu;
    struct ui_popup popup;
    enum intent asked;     /* not INTENT_NONE: the sheet is up */
    bool going;            /* "Go to line" is up */
    struct field line_number;
    bool finding, replacing, match_case; /* the find bar is open; with its second row; capitals count */
    struct field find, replacement;
    enum findbar_part focus; /* the bar's box that takes the keys, FINDBAR_NOTHING while the text does */
    uint32_t find_origin;    /* where a search that follows the typing begins */
    char count[48];          /* what the bar says of the search */
    uint32_t bracket[2];     /* the matched pair beside the caret, PAINT_NO_BRACKET for none */
    bool all_changed;      /* the next drawing is of everything */
    bool closing;
    char note[160];        /* what the status line says at its right */
    char title[NAMES_TITLE];
    enum window_pointer pointer;
    struct clipboard_area *clipboard;
    char language_label[LANGUAGES][48];
    struct ui_popup_item language_item[LANGUAGES];
} s;

static struct ui_menu_item file_items[] = {{"New", ID_NEW, false},         {"Open...", ID_OPEN, false}, {"Save", ID_SAVE, false},
                                           {"Save as...", ID_SAVE_AS, false}, {NULL, 0, false},            {"Close", ID_CLOSE, false}};
static struct ui_menu_item edit_items[] = {
    {"Undo", ID_UNDO, false},           {"Redo", ID_REDO, false},         {NULL, 0, false},
    {"Cut", ID_CUT, false},             {"Copy", ID_COPY, false},         {"Paste", ID_PASTE, false},
    {"Select all", ID_SELECT_ALL, false}, {"Duplicate line", ID_DUPLICATE, false}, {NULL, 0, false},
    {"Find...", ID_FIND, false},        {"Find next", ID_FIND_NEXT, false}, {"Find previous", ID_FIND_PREVIOUS, false},
    {"Replace...", ID_REPLACE, false},  {"Go to line...", ID_GOTO, false}};
enum { VIEW_NUMBERS, VIEW_WRAP, VIEW_SPACES, VIEW_PREVIEW }; /* the marked items' places in the View list */
static struct ui_menu_item view_items[] = {{"Line numbers", ID_NUMBERS, false},
                                           {"Word wrap", ID_WRAP, false},
                                           {"Indent with spaces", ID_SPACES, false},
                                           {"Markdown preview styling", ID_PREVIEW, false},
                                           {NULL, 0, false},
                                           {"Language...", ID_LANGUAGE_LIST, false}};
static struct ui_menu_title titles[] = {{"File", file_items, 6}, {"Edit", edit_items, 14}, {"View", view_items, 6}};
static const struct ui_popup_item popup_items[] = {{"Cut", ID_CUT, false, NULL, 0},   {"Copy", ID_COPY, false, NULL, 0},
                                                   {"Paste", ID_PASTE, false, NULL, 0}, {NULL, 0, false, NULL, 0},
                                                   {"Select all", ID_SELECT_ALL, false, NULL, 0}};

/* ── what is shown ─────────────────────────────────────────────────────── */

/* How wide the line numbers' column is now: as the count of lines needs, nothing when they are not shown. */
static int32_t numbers_width(void) {
    return s.set.line_numbers ? gutter_width(s.ed.text.lines, faces_measure(&s.faces, style_plain(), '0', 0)) : 0;
}

static struct paint_layout layout(void) {
    return paint_layout(s.win.canvas.width, s.win.canvas.height, numbers_width(), findbar_height(s.finding, s.replacing));
}

static struct paint_scene scene(void) {
    return (struct paint_scene){.window = &s.win.canvas, .faces = &s.faces, .view = &s.view, .editor = &s.ed, .scroll = s.scroll,
                                .sideways = s.sideways, .numbers = numbers_width(), .panel = findbar_height(s.finding, s.replacing),
                                .bracket = {s.bracket[0], s.bracket[1]}};
}

/* How the page is to be shown now: as wide as the window leaves it, in the settings' way and the file's language. */
static struct view_mode mode_now(void) {
    struct paint_layout l = layout();
    return (struct view_mode){.width = paint_page_width(&l), .wrap = s.set.word_wrap, .language = (uint8_t)s.language,
                              .preview = s.set.markdown_preview};
}

/* The page laid out anew at the next settling, and all of it drawn: its width, language or way of showing changed. */
static void reshape(void) {
    view_shape(&s.view, mode_now());
    s.all_changed = true;
}

/* What the status line says at its right, until the next thing done. */
static void say(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(s.note, sizeof s.note, format, arguments);
    va_end(arguments);
}

/* The status line's facts: where the caret is, how much is selected, the language, wrapping, the line ends. */
static void status_facts(char *facts, size_t room) {
    const struct buffer *text = &s.ed.text;
    uint32_t from, to;
    struct status_facts now = {.line = buffer_line_of(text, s.ed.caret) + 1u, .column = cursor_column(text, s.ed.caret) + 1u,
                               .language = syn_language_name(s.language), .wrap = s.set.word_wrap, .endings = endings_name(s.endings)};
    now.selected = editor_selection(&s.ed, &from, &to) ? cursor_characters(text, from, to) : 0;
    status_format(&now, facts, room);
}

/* Whether a sheet or a menu lies over the text. */
static bool something_lies_over(void) {
    return s.asked != INTENT_NONE || s.going || ui_menu_is_open(&s.menu) || s.popup.open;
}

/* The sheets, the menu and the right-click menu: whatever of them is up, over the text. */
static void draw_what_lies_over(const struct paint_scene *now) {
    char words[96];
    if (s.asked != INTENT_NONE) {
        snprintf(words, sizeof words, "Save the changes to %.48s?", s.path[0] != '\0' ? names_leaf(s.path) : NAMES_UNTITLED);
        paint_sheet(now, words, "They are lost if they are not saved.");
    }
    if (s.going) {
        snprintf(words, sizeof words, "1 to %u. Return goes there, Escape leaves.", s.ed.text.lines);
        paint_goto(now, &s.line_number, words);
    }
    ui_menu_draw(&s.menu, &s.win.canvas);
    if (s.popup.open) {
        ui_popup_draw(&s.popup, &s.win.canvas);
    }
}

/* The View menu's marks as the settings are. */
static void mark_the_view_menu(void) {
    view_items[VIEW_NUMBERS].checked = s.set.line_numbers;
    view_items[VIEW_WRAP].checked = s.set.word_wrap;
    view_items[VIEW_SPACES].checked = s.set.indent_with_spaces;
    view_items[VIEW_PREVIEW].checked = s.set.markdown_preview;
}

/* All of the window's content drawn, and said as a list where the desktop takes one (ui_draw_begin). */
static void draw_everything(void) {
    struct paint_scene now = scene();
    struct paint_find find = {.find = &s.find, .replacement = &s.replacement, .focus = s.focus, .replacing = s.replacing,
                              .match_case = s.match_case, .count = s.count};
    struct canvas_rect body = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height - UI_CONTENT_TOP};
    char facts[160];
    status_facts(facts, sizeof facts);
    mark_the_view_menu();
    s.all_changed = false;
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, UI_PAPER);
        paint_text(&now, s.scroll, s.scroll + layout().text.h);
        paint_scrollbar(&now);
        paint_findbar(&now, &find);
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
    if (s.ui.says != 0 || something_lies_over()) {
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

/* How far sideways the page is scrolled so that x of it shows, with a
 * little room before the right edge; not at all when lines are wrapped. */
static int32_t sideways_showing(float x) {
    int32_t at = (int32_t)x, shown = (int32_t)s.view.mode.width, sideways = s.sideways;
    if (s.set.word_wrap) {
        return 0;
    }
    if (at < sideways) {
        sideways = at - SIDE_MARGIN;
    } else if (at > sideways + shown - SIDE_MARGIN) {
        sideways = at - shown + SIDE_MARGIN;
    }
    return sideways > 0 ? sideways : 0;
}

/* The page scrolled so that the caret shows: its row, and where it stands in it. */
static void show_the_caret(void) {
    struct view_place place = view_place(&s.view, s.ed.caret);
    int32_t shown = layout().text.h;
    if (place.y < s.scroll) {
        s.scroll = place.y;
    } else if (place.y + place.height > s.scroll + shown) {
        s.scroll = place.y + place.height - shown;
    }
    s.scroll = scroll_within(s.scroll);
    s.sideways = sideways_showing(place.x);
}

/* The matched pair of brackets beside the caret noted for the picture; none while something is selected. */
static void find_the_brackets(void) {
    uint32_t from, to;
    bool found = !editor_selection(&s.ed, &from, &to) && bracket_match(&s.ed.text, s.ed.caret, &s.bracket[0], &s.bracket[1]);
    if (!found) {
        s.bracket[0] = PAINT_NO_BRACKET, s.bracket[1] = PAINT_NO_BRACKET;
    }
}

/* ── one thing done ────────────────────────────────────────────────────── */

/* How the page stood before something was done: what is compared after, to draw no more than changed. */
struct moment {
    int32_t height, scroll, sideways;
    int32_t caret_from, caret_to; /* the caret's line: all its rows */
    bool marked;                  /* something was selected, or a pair of brackets marked: they may be anywhere */
};

static struct moment moment_now(void) {
    const struct view_line *line = view_line(&s.view, buffer_line_of(&s.ed.text, s.ed.caret));
    uint32_t from, to;
    return (struct moment){.height = view_height(&s.view), .scroll = s.scroll, .sideways = s.sideways, .caret_from = line->top,
                           .caret_to = line->top + (int32_t)line->rows * line->row_height,
                           .marked = editor_selection(&s.ed, &from, &to) || s.bracket[0] != PAINT_NO_BRACKET};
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

/* There is nothing left to show the text with. */
static void give_up(void) {
    fprintf(stderr, "rio-edit: no memory\n");
    exit(1);
}

/* The lines that changed laid out again. A change whose layout finds no
 * memory is taken back, so that the page and the text stay one. */
static void lay_out_the_change(int32_t *from, int32_t *to) {
    if (view_refresh(&s.view, from, to)) {
        return;
    }
    (void)editor_undo(&s.ed);
    say("There is not enough memory for that.");
    if (!view_refresh(&s.view, from, to)) {
        give_up();
    }
}

/* The line numbers' column grows with the count of lines: when it did, the
 * page has another width and is laid out again. */
static void keep_the_page_fitting(void) {
    if (mode_now().width == s.view.mode.width) {
        return;
    }
    reshape();
    if (!view_refresh(&s.view, NULL, NULL)) {
        give_up();
    }
}

/* Whether the whole page must be drawn after something was done, and not only the rows that changed. */
static bool page_differs(const struct moment *before, const struct moment *now) {
    bool moved = now->height != before->height || now->scroll != before->scroll || now->sideways != before->sideways;
    return s.all_changed || moved || now->marked || before->marked || s.finding;
}

/* After something was done: the page laid out and scrolled to the caret,
 * and drawn: only the rows that changed when the page is otherwise as it
 * was, else all of it. */
static void settle(struct moment before) {
    int32_t from = 0, to = 0;
    struct moment now;
    lay_out_the_change(&from, &to);
    keep_the_page_fitting();
    find_the_brackets();
    show_the_caret();
    refresh_title();
    now = moment_now();
    if (page_differs(&before, &now)) {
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

/* The bytes `from` up to `to` of the text as memory of the caller's to free, a NUL after them; NULL with no memory. */
static char *copy_of_text(uint32_t from, uint32_t to) {
    char *copy = malloc((size_t)(to - from) + 1u);
    if (copy != NULL) {
        copy[buffer_copy(&s.ed.text, from, to - from, copy)] = '\0';
    }
    return copy;
}

/* A new line that begins with the blanks the line it is broken from begins with. */
static void do_return(void) {
    char put[1u + LINES_INDENT_KEPT] = "\n";
    uint32_t from, to, start, before;
    (void)editor_selection(&s.ed, &from, &to);
    start = buffer_line_start(&s.ed.text, buffer_line_of(&s.ed.text, from));
    before = from - start < LINES_INDENT_KEPT ? from - start : LINES_INDENT_KEPT;
    before = buffer_copy(&s.ed.text, start, before, put + 1);
    note_if_refused(editor_put(&s.ed, put, 1u + lines_leading_blanks(put + 1, before)));
}

/* Whether the selection reaches over a line's end. */
static bool selection_spans_lines(void) {
    uint32_t from, to;
    return editor_selection(&s.ed, &from, &to) && buffer_line_of(&s.ed.text, from) != buffer_line_of(&s.ed.text, to);
}

/* After the lines from `from` on were shifted into `n` bytes: they stay
 * selected when something was; a caret alone stays at its character, which
 * moved back by the `lost` bytes its line lost. */
static void select_the_shifted(bool selected, uint32_t from, uint32_t n, uint32_t caret, uint32_t lost) {
    if (selected) {
        editor_select(&s.ed, from, from + n);
    } else {
        editor_go(&s.ed, caret - from > lost ? caret - lost : from, false);
    }
}

/* The lines the selection touches (the caret's line with none) moved in by
 * one step, or `out` by one, as one step for undo. */
static void shift_the_lines(bool out) {
    uint32_t from, to, begins, ends, n = 0, lost = 0, caret = s.ed.caret;
    bool selected = editor_selection(&s.ed, &begins, &ends);
    char *old, *shifted = NULL;
    editor_selected_lines(&s.ed, &from, &to);
    old = copy_of_text(from, to);
    if (old != NULL) {
        shifted = out ? lines_unindented(old, to - from, &n, &lost) : lines_indented(old, to - from, s.set.indent_with_spaces, &n);
    }
    if (shifted == NULL) {
        say("There is not enough memory for that.");
    } else if (n != to - from && editor_replace(&s.ed, from, to, shifted, n)) {
        select_the_shifted(selected, from, n, caret, out ? lost : 0);
    } else {
        note_if_refused(n == to - from);
    }
    free(old);
    free(shifted);
}

/* Tab: over lines that are selected it moves them in; with Shift it moves the lines out; else it types a step. */
static void do_tab(void) {
    char put[LINES_INDENT_WIDTH];
    uint32_t from, to;
    if (s.shift || selection_spans_lines()) {
        shift_the_lines(s.shift);
        return;
    }
    (void)editor_selection(&s.ed, &from, &to);
    note_if_refused(editor_type(&s.ed, put, lines_tab(s.set.indent_with_spaces, cursor_column(&s.ed.text, from), put)));
}

static void do_back_tab(void) {
    shift_the_lines(true);
}

/* The caret's line, or the lines the selection touches, written once more under themselves; the caret and the selection go to the copy. */
static void do_duplicate(void) {
    uint32_t from, to, anchor = s.ed.anchor, caret = s.ed.caret, n;
    char *copy;
    editor_selected_lines(&s.ed, &from, &to);
    n = to - from + 1u;
    copy = malloc(n);
    if (copy == NULL) {
        say("There is not enough memory for that.");
        return;
    }
    copy[0] = '\n';
    (void)buffer_copy(&s.ed.text, from, to - from, copy + 1);
    if (editor_replace(&s.ed, to, to, copy, n)) {
        editor_select(&s.ed, anchor + n, caret + n);
    } else {
        note_if_refused(false);
    }
    free(copy);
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

static void search_as_typed(void);

/* Pasted text put where the keys go: into the find bar's box (its first line, when it fits), else into the text. */
static void put_pasted(char *text, uint32_t n) {
    if (s.focus == FINDBAR_NOTHING) {
        note_if_refused(editor_put(&s.ed, text, (uint32_t)endings_to_lf(text, n)));
    } else if (!field_insert(s.focus == FINDBAR_FIND ? &s.find : &s.replacement, text, n)) {
        say("That does not fit the box.");
    } else {
        search_as_typed();
    }
}

/* The clipboard's text put in. It is another program's word: taken only
 * when it is UTF-8 text, its line ends made the editor's. */
static void do_paste(void) {
    char *text = malloc(CLIPBOARD_TEXT_MAX);
    uint32_t n = text != NULL && s.clipboard != NULL ? clipboard_take(s.clipboard, text, CLIPBOARD_TEXT_MAX, NULL) : 0;
    if (n != 0 && (utf8_has_nul(text, n) || !utf8_valid(text, n))) {
        say("What the clipboard holds is not text.");
    } else if (n != 0) {
        put_pasted(text, n);
    }
    free(text);
}

/* ── finding ───────────────────────────────────────────────────────────── */

/* All of the text as one run of memory, good until the next change. */
static const char *whole_text(uint32_t *n) {
    *n = s.ed.text.length;
    return buffer_span(&s.ed.text, 0, n);
}

/* What the find bar's box asks for, made ready to search with. */
static void prepare_the_query(struct find_query *q) {
    find_prepare(q, s.find.text, s.find.n, s.match_case);
}

/* A match shown: selected, and counted among all of them in the bar; or the bar says there is none. */
static void show_the_match(const struct find_query *q, uint32_t at) {
    uint32_t n;
    const char *text = whole_text(&n);
    struct find_tally tally = find_count(q, text, n, at);
    if (at == FIND_NONE) {
        snprintf(s.count, sizeof s.count, "%s", q->n != 0 ? "No matches" : "");
        return;
    }
    editor_select(&s.ed, at, at + q->n);
    snprintf(s.count, sizeof s.count, "%u of %u", tally.ordinal, tally.total);
}

/* The next match at or after `from`, or the last one that begins before it;
 * past the text's end the search goes round, and says so. */
static void search(uint32_t from, bool forward) {
    struct find_query q;
    uint32_t n, at;
    const char *text = whole_text(&n);
    prepare_the_query(&q);
    at = forward ? find_next(&q, text, n, from) : find_previous(&q, text, n, from);
    if (at == FIND_NONE) {
        at = forward ? find_next(&q, text, n, 0) : find_previous(&q, text, n, UINT32_MAX);
        if (at != FIND_NONE) {
            say(forward ? "The search went on from the text's start." : "The search went on from the text's end.");
        }
    }
    show_the_match(&q, at);
}

/* The search follows the typing: from where it began, for what the box holds now. */
static void search_as_typed(void) {
    if (s.focus == FINDBAR_FIND) {
        search(s.find_origin, true);
    }
}

/* The find bar opened with the keys in its first box; what is selected in one line is what to find. */
static void open_the_bar(bool replacing) {
    uint32_t from, to, n = 0;
    char *selected = editor_selected(&s.ed, &n);
    (void)editor_selection(&s.ed, &from, &to);
    if (selected != NULL && n < FIELD_BYTES && memchr(selected, '\n', n) == NULL) {
        field_set(&s.find, selected, n);
    }
    free(selected);
    s.finding = true, s.replacing = replacing, s.focus = FINDBAR_FIND;
    s.find_origin = from, s.all_changed = true;
    s.find.caret = s.find.n;
    search_as_typed();
}

static void do_find(void) {
    open_the_bar(false);
}

static void do_replace(void) {
    open_the_bar(true);
}

static void close_the_bar(void) {
    s.finding = false, s.focus = FINDBAR_NOTHING;
    s.all_changed = true;
}

/* The match after the selection (or the caret); with nothing to find yet, the bar is opened to ask. */
static void do_find_next(void) {
    uint32_t from, to;
    (void)editor_selection(&s.ed, &from, &to);
    if (s.find.n == 0) {
        open_the_bar(false);
        return;
    }
    search(to, true);
    s.find_origin = s.ed.anchor < s.ed.caret ? s.ed.anchor : s.ed.caret;
}

static void do_find_previous(void) {
    uint32_t from, to;
    (void)editor_selection(&s.ed, &from, &to);
    if (s.find.n == 0) {
        open_the_bar(false);
        return;
    }
    search(from, false);
    s.find_origin = s.ed.anchor < s.ed.caret ? s.ed.anchor : s.ed.caret;
}

/* F3, and Shift with it for the one before. */
static void do_find_again(void) {
    if (s.shift) {
        do_find_previous();
    } else {
        do_find_next();
    }
}

/* The selected match replaced by the second box's words, then the next match shown; with no match selected, only that. */
static void do_replace_one(void) {
    struct find_query q;
    uint32_t n, from, to;
    const char *text = whole_text(&n);
    prepare_the_query(&q);
    (void)editor_selection(&s.ed, &from, &to);
    if (q.n != 0 && to - from == q.n && find_next(&q, text, n, from) == from) {
        note_if_refused(editor_replace(&s.ed, from, to, s.replacement.text, s.replacement.n));
    }
    search(s.ed.caret, true);
}

/* Every match replaced, as one step for undo. */
static void do_replace_all(void) {
    struct find_query q;
    struct find_replaced r;
    uint32_t n;
    const char *text = whole_text(&n);
    prepare_the_query(&q);
    r = find_replace_all(&q, text, n, s.replacement.text, s.replacement.n, BUFFER_BYTES_MAX);
    if (r.failed) {
        say("Not replaced: the text would pass 16 MiB, or there is no memory.");
    } else if (r.count == 0) {
        say("Nothing to replace.");
    } else if (editor_replace(&s.ed, r.from, r.to, r.bytes, r.n)) {
        say("Replaced %u.", r.count);
        snprintf(s.count, sizeof s.count, "%s", "");
    }
    free(r.bytes);
}

static void do_toggle_case(void) {
    s.match_case = !s.match_case;
    s.all_changed = true;
    if (s.finding && s.find.n != 0) {
        search(s.find_origin, true);
    }
}

/* Return in the bar: the next match (with Shift the one before) from the first box; from the second, this match replaced (with Control all of them). */
static void do_bar_return(void) {
    if (s.focus == FINDBAR_REPLACEMENT && s.control) {
        do_replace_all();
    } else if (s.focus == FINDBAR_REPLACEMENT) {
        do_replace_one();
    } else {
        do_find_again();
    }
}

/* Tab in the bar: the keys go to its other box, when it has two. */
static void do_bar_tab(void) {
    s.focus = s.replacing && s.focus == FINDBAR_FIND ? FINDBAR_REPLACEMENT : FINDBAR_FIND;
    s.all_changed = true;
}

static void focus_find(void) {
    s.focus = FINDBAR_FIND, s.all_changed = true;
}

static void focus_replacement(void) {
    s.focus = FINDBAR_REPLACEMENT, s.all_changed = true;
}

/* ── going to a line ───────────────────────────────────────────────────── */

static void do_goto(void) {
    field_set(&s.line_number, "", 0);
    s.going = true, s.all_changed = true;
}

/* A key while "Go to line" is up: Return goes to the line typed, Escape leaves, anything else is the box's. */
static void key_in_goto(uint32_t keysym) {
    struct moment before = begin();
    uint32_t line = lines_number(s.line_number.text, s.line_number.n, s.ed.text.lines);
    bool entered = keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER;
    if (entered && line != 0) {
        editor_go(&s.ed, buffer_line_start(&s.ed.text, line - 1u), false);
    } else if (entered) {
        say("That is no line number.");
    } else if (keysym != KEY_ESCAPE) {
        (void)field_key(&s.line_number, keysym);
    }
    s.going = !(keysym == KEY_ESCAPE || (entered && line != 0));
    s.all_changed = true;
    settle(before);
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
        give_up();
    }
    s.scroll = 0, s.sideways = 0;
    reshape();
    return taken;
}

/* The file's name is `path` from now on (empty: none yet); its ending says which language's colours it gets. */
static void name_the_text(const char *path) {
    snprintf(s.path, sizeof s.path, "%s", path);
    s.language = syn_language_of_name(s.path);
    reshape();
}

static void new_text(void) {
    s.endings = ENDINGS_LF;
    name_the_text("");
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
    s.endings = t.endings;
    name_the_text(path);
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

/* The text saved under a name asked for with Files' chooser; the name decides the language. */
static bool save_as(void) {
    char folder[NAMES_PATH], path[NAMES_PATH];
    bool chosen;
    names_folder(s.path, home(), folder);
    chosen = chooser_save(folder, s.path[0] != '\0' ? names_leaf(s.path) : NAMES_UNTITLED ".txt", path, sizeof path);
    s.all_changed = true;
    if (!chosen || !write_to(path)) {
        return false;
    }
    name_the_text(path);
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

/* ── the view's choices ────────────────────────────────────────────────── */

/* One of the settings switched over, kept for the next run, and the page shown its way. */
static void switch_setting(bool *setting) {
    *setting = !*setting;
    if (!settings_save(s.settings_path, &s.set)) {
        say("The setting holds for now; it could not be written to keep.");
    }
    reshape();
}

static void do_numbers(void) {
    switch_setting(&s.set.line_numbers);
}

static void do_wrap(void) {
    switch_setting(&s.set.word_wrap);
}

static void do_spaces(void) {
    switch_setting(&s.set.indent_with_spaces);
}

static void do_preview(void) {
    switch_setting(&s.set.markdown_preview);
}

/* The list of languages opened beside the View menu, the one in use marked. */
static void do_language_list(void) {
    struct canvas_rect window = {0, UI_CONTENT_TOP, s.win.canvas.width, s.win.canvas.height};
    struct canvas_rect list = ui_menu_list_rect(&s.menu, VIEW_MENU);
    for (uint32_t i = 0; i < LANGUAGES; i++) {
        snprintf(s.language_label[i], sizeof s.language_label[i], "%s%s", i == (uint32_t)s.language ? "\xe2\x80\xa2 " : "   ",
                 syn_language_name((enum syn_language)i));
        s.language_item[i] = (struct ui_popup_item){s.language_label[i], ID_LANGUAGE + i, false, NULL, 0};
    }
    ui_popup_open(&s.popup, &s.faces.ui, s.language_item, LANGUAGES, window, list.x + list.w, list.y);
    s.all_changed = true;
}

/* The language chosen from the list becomes the text's, until the file is named anew. */
static void do_language(void) {
    s.language = s.language_wanted < LANGUAGES ? (enum syn_language)s.language_wanted : LANG_PLAIN;
    reshape();
}

/* ── keys ──────────────────────────────────────────────────────────────── */

struct binding {
    uint32_t keysym;
    command what;
};

static const struct binding keys_alone[] = {
    {KEY_LEFT, do_left},       {KEY_RIGHT, do_right},         {KEY_UP, do_up},          {KEY_DOWN, do_down},     {KEY_HOME, do_home},
    {KEY_END, do_end},         {KEY_PAGE_UP, do_page_up},     {KEY_PAGE_DOWN, do_page_down}, {KEY_RETURN, do_return}, {KEY_KEYPAD_ENTER, do_return},
    {KEY_TAB, do_tab},         {KEY_BACK_TAB, do_back_tab},   {KEY_BACKSPACE, do_backspace}, {KEY_DELETE, do_delete}, {KEY_F3, do_find_again},
};

static const struct binding keys_with_control[] = {
    {'a', do_select_all}, {'c', do_copy},      {'x', do_cut},     {'v', do_paste}, {'z', do_undo},     {'y', do_redo},
    {'s', do_save},       {'o', do_open},      {'n', do_new},     {'w', do_close}, {'f', do_find},     {'h', do_replace},
    {'g', do_goto},       {'d', do_duplicate}, {'i', do_toggle_case},
};

/* While the keys are the find bar's: what is not here is typed into its box. */
static const struct binding keys_in_the_bar[] = {
    {KEY_RETURN, do_bar_return}, {KEY_KEYPAD_ENTER, do_bar_return}, {KEY_TAB, do_bar_tab},      {KEY_BACK_TAB, do_bar_tab},
    {KEY_F3, do_find_again},     {KEY_DOWN, do_find_next},          {KEY_UP, do_find_previous},
};

/* What the menus' items do, by their number. */
static const command command_of_id[IDS] = {
    [ID_NEW] = do_new,         [ID_OPEN] = do_open,                   [ID_SAVE] = do_save,          [ID_SAVE_AS] = do_save_as,
    [ID_CLOSE] = do_close,     [ID_UNDO] = do_undo,                   [ID_REDO] = do_redo,          [ID_CUT] = do_cut,
    [ID_COPY] = do_copy,       [ID_PASTE] = do_paste,                 [ID_SELECT_ALL] = do_select_all, [ID_FIND] = do_find,
    [ID_FIND_NEXT] = do_find_next, [ID_FIND_PREVIOUS] = do_find_previous, [ID_REPLACE] = do_replace, [ID_GOTO] = do_goto,
    [ID_DUPLICATE] = do_duplicate, [ID_NUMBERS] = do_numbers,         [ID_WRAP] = do_wrap,          [ID_SPACES] = do_spaces,
    [ID_PREVIEW] = do_preview, [ID_LANGUAGE_LIST] = do_language_list,
};

/* What a press on the find bar's parts does. */
static const command command_of_part[FINDBAR_PARTS] = {
    [FINDBAR_FIND] = focus_find,        [FINDBAR_PREVIOUS] = do_find_previous,     [FINDBAR_NEXT] = do_find_next,
    [FINDBAR_CASE] = do_toggle_case,    [FINDBAR_CLOSE] = close_the_bar,           [FINDBAR_REPLACEMENT] = focus_replacement,
    [FINDBAR_REPLACE] = do_replace_one, [FINDBAR_REPLACE_ALL] = do_replace_all,
};

#define BINDINGS(table) (sizeof(table) / sizeof((table)[0]))

/* The command a key is bound to in a table, or NULL. */
static command bound(const struct binding *table, size_t bindings, uint32_t keysym) {
    for (size_t i = 0; i < bindings; i++) {
        if (table[i].keysym == keysym) {
            return table[i].what;
        }
    }
    return NULL;
}

/* The command of a key going down: with Control held its shortcut; else the
 * find bar's while the keys are its, the text's otherwise. NULL for a key
 * that is none. */
static command command_of_key(uint32_t keysym) {
    command with_control = s.control ? bound(keys_with_control, BINDINGS(keys_with_control), keys_lower(keysym)) : NULL;
    if (with_control != NULL) {
        return with_control;
    }
    if (s.focus != FINDBAR_NOTHING) {
        return bound(keys_in_the_bar, BINDINGS(keys_in_the_bar), keysym);
    }
    return bound(keys_alone, BINDINGS(keys_alone), keysym);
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

/* A key given to the find bar's box that has the keys; the search follows what is typed to find. */
static void key_in_the_box(uint32_t keysym) {
    struct moment before = begin();
    if (field_key(s.focus == FINDBAR_FIND ? &s.find : &s.replacement, keysym) == FIELD_CHANGED) {
        search_as_typed();
    }
    s.all_changed = true;
    settle(before);
}

/* Escape shuts whichever menu is open; with none open, the find bar. */
static void escape(void) {
    if (ui_menu_is_open(&s.menu) || s.popup.open) {
        ui_menu_close(&s.menu);
        ui_popup_close(&s.popup);
        draw_everything();
    } else if (s.finding) {
        run(close_the_bar);
    }
}

/* A key that is no command: typed into the find bar's box or the text; nothing with Control held. */
static void key_typed(uint32_t keysym) {
    if (s.control) {
        return;
    }
    if (s.focus != FINDBAR_NOTHING) {
        key_in_the_box(keysym);
    } else {
        type_key(keysym);
    }
}

static void on_key(const struct window_event *ev) {
    command what;
    if (is_modifier(ev) || ev->down == 0) {
        return;
    }
    if (s.asked != INTENT_NONE) {
        answer(sheet_answer_of_key(ev->keysym));
    } else if (s.going) {
        key_in_goto(ev->keysym);
    } else if (ev->keysym == KEY_ESCAPE) {
        escape();
    } else if ((what = command_of_key(ev->keysym)) != NULL) {
        run(what);
    } else {
        key_typed(ev->keysym);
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

/* The page scrolled sideways to `sideways`, no further than the widest line that shows reaches; drawn if that moved it. */
static void scroll_sideways_to(int32_t sideways) {
    int32_t shown = (int32_t)s.view.mode.width;
    int32_t furthest = (int32_t)view_widest(&s.view, s.scroll, s.scroll + layout().text.h) - shown + SIDE_MARGIN;
    furthest = furthest > s.sideways ? furthest : s.sideways;
    sideways = sideways < 0 ? 0 : sideways > furthest ? furthest : sideways;
    if (sideways != s.sideways && !s.set.word_wrap) {
        s.sideways = sideways;
        draw_everything();
    }
}

/* A command chosen from a menu: everything is drawn after, since a menu lay over the text. */
static void choose(uint32_t id) {
    s.all_changed = true;
    if (id >= ID_LANGUAGE && id < ID_LANGUAGE + LANGUAGES) {
        s.language_wanted = id - ID_LANGUAGE;
        run(do_language);
    } else if (id < IDS && command_of_id[id] != NULL) {
        run(command_of_id[id]);
    }
}

/* The position in the text under a point of the window. */
static uint32_t position_at(int32_t x, int32_t y) {
    struct paint_layout l = layout();
    return view_at(&s.view, (float)(x - paint_page_x(&l) + s.sideways), y - l.text.y + s.scroll);
}

/* The line whose rows are under row `y` of the window. */
static uint32_t line_at(int32_t y) {
    return view_line_at(&s.view, y - layout().text.y + s.scroll);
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

/* A press on the line numbers: the caret goes to that line's start, and a drag from here selects whole lines. */
static void press_on_the_numbers(const struct window_event *ev) {
    struct moment before = begin();
    s.drag = DRAG_LINES, s.drag_line = line_at(ev->y), s.drag_reached = s.drag_line;
    editor_select_lines(&s.ed, s.drag_line, s.drag_line);
    settle(before);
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

/* A press on the find bar: what its part under the pointer does. */
static void press_on_the_panel(const struct window_event *ev) {
    enum findbar_part part = findbar_at(layout().panel, s.replacing, ev->x, ev->y);
    if (command_of_part[part] != NULL) {
        run(command_of_part[part]);
    }
}

/* A press in the text's rectangle: the keys are the text's again; on the numbers or in the page. */
static void press_in_the_page(const struct window_event *ev, const struct paint_layout *l) {
    if (s.focus != FINDBAR_NOTHING) {
        s.focus = FINDBAR_NOTHING, s.all_changed = true;
    }
    if (ev->x < l->text.x + l->numbers) {
        press_on_the_numbers(ev);
    } else {
        press_in_the_text(ev);
    }
}

static void press(const struct window_event *ev) {
    struct paint_layout l = layout();
    if (inside(l.text, ev->x, ev->y)) {
        press_in_the_page(ev, &l);
    } else if (inside(l.panel, ev->x, ev->y)) {
        press_on_the_panel(ev);
    } else if (ev->x >= l.bar.x && ev->y >= l.text.y && ev->y < l.text.y + l.text.h) {
        press_on_the_bar(ev->y);
    }
}

/* The pointer moved down the numbers with the button held: whole lines are selected, from where it began to where it is. */
static void drag_over_lines(const struct window_event *ev) {
    uint32_t reached = line_at(ev->y);
    struct moment before;
    if (reached == s.drag_reached) {
        return;
    }
    before = begin();
    s.drag_reached = reached;
    editor_select_lines(&s.ed, s.drag_line, reached);
    settle(before);
}

/* The pointer moved over the text with the button held: the selection reaches to where it is. */
static void drag_over_text(const struct window_event *ev) {
    uint32_t at = position_at(ev->x, ev->y);
    struct moment before;
    if (at == s.ed.caret) {
        return;
    }
    before = begin();
    editor_go(&s.ed, at, true);
    settle(before);
}

/* The pointer moved with the button held: the thumb follows it, or the selection does. */
static void drag(const struct window_event *ev) {
    struct paint_scene now = scene();
    struct scrollbar bar = paint_scrollbar_of(&now);
    if (s.drag == DRAG_THUMB) {
        scroll_to(scrollbar_scroll_for(&bar, ev->y - layout().bar.y - s.grip));
    } else if (s.drag == DRAG_LINES) {
        drag_over_lines(ev);
    } else {
        drag_over_text(ev);
    }
}

/* The wheel moves the page three rows; with Shift, sideways when lines are not wrapped. */
static void turn_the_wheel(uint32_t buttons) {
    int32_t way = (buttons & WHEEL_UP) != 0 ? -1 : 1;
    if (s.shift) {
        scroll_sideways_to(s.sideways + way * WHEEL_COLUMNS * (int32_t)faces_measure(&s.faces, style_plain(), '0', 0));
    } else {
        scroll_to(s.scroll + way * WHEEL_ROWS * style_row_height(NULL));
    }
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

/* The pointer is the text beam over the page, the arrow over everything else and under anything that lies over the text. */
static void shape_the_pointer(const struct window_event *ev) {
    struct paint_layout l = layout();
    bool on_the_page = inside(l.text, ev->x, ev->y) && ev->x >= l.text.x + l.numbers;
    enum window_pointer shape = !something_lies_over() && on_the_page ? POINTER_TEXT : POINTER_ARROW;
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

/* A pointer event while a sheet is up: a press on one of the question's answers gives it; nothing else is taken. */
static void pointer_on_a_sheet(const struct window_event *ev, uint32_t fresh) {
    s.menu.was_down = (ev->buttons & LEFT_BUTTON) != 0;
    if (s.asked != INTENT_NONE && (fresh & LEFT_BUTTON) != 0) {
        answer(sheet_answer_at(sheet_card(s.win.canvas.width, s.win.canvas.height, UI_CONTENT_TOP), ev->x, ev->y));
    }
}

/* The pointer is a sheet's while one is up, then a menu's, then the page's. */
static void on_pointer(const struct window_event *ev) {
    uint32_t fresh = ev->buttons & ~s.buttons;
    s.buttons = ev->buttons;
    if (s.asked != INTENT_NONE || s.going) {
        pointer_on_a_sheet(ev, fresh);
    } else if (!pointer_is_a_menus(ev)) {
        pointer_on_the_page(ev, fresh);
    }
    shape_the_pointer(ev);
}

/* ── the window ────────────────────────────────────────────────────────── */

/* The desktop asks for another size: taken when it is not too small, and the page laid out at its new width. */
static void take_size(int32_t width, int32_t height) {
    struct moment before;
    if (width < WIN_W_MIN || height < WIN_H_MIN || ui_window_resize(&s.ui, &s.win, width, height) != 0) {
        return;
    }
    before = begin();
    reshape();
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
        name_the_text(path);
        say("A new file: it is made when it is saved.");
    }
}

/* What is kept between runs read from its file under the home folder; the defaults without it. */
static void load_the_settings(void) {
    s.set = settings_default();
    if (settings_path(home(), s.settings_path)) {
        s.set = settings_load(s.settings_path);
    }
}

/* The fonts, the settings, an empty text and its page, before there is a window. */
static bool make_ready(void) {
    struct paint_layout l;
    const char *missing = "";
    struct view_mode mode;
    if (!faces_load(&s.faces, &missing)) {
        fprintf(stderr, "rio-edit: no font %s\n", missing);
        return false;
    }
    load_the_settings();
    s.bracket[0] = PAINT_NO_BRACKET, s.bracket[1] = PAINT_NO_BRACKET;
    l = paint_layout(WIN_W, WIN_H, s.set.line_numbers ? gutter_width(1, faces_measure(&s.faces, style_plain(), '0', 0)) : 0, 0);
    mode = (struct view_mode){.width = paint_page_width(&l), .wrap = s.set.word_wrap, .language = LANG_PLAIN, .preview = s.set.markdown_preview};
    if (!editor_init(&s.ed, NULL, 0) || !view_init(&s.view, &s.ed.text, faces_measure, &s.faces, mode)) {
        fprintf(stderr, "rio-edit: no memory\n");
        return false;
    }
    return true;
}

static bool open_the_window(void) {
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, WIN_W, WIN_H, "Notepad") != 0) {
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
