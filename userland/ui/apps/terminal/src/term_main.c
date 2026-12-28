/* rio-terminal — the Terminal: a window (libui) showing the screens of ptys
 * the QuokkaOS shell runs on, one a tab (sessions.h). Keys go down the
 * showing tab's pty as an xterm sends them; what comes back draws on its vt
 * (vt.h), whose changed rows are painted in Go Mono, each glyph rasterised
 * once for the size in use and kept.
 *
 * Its menu (plan E4.11, as Konsole's) opens and closes tabs, makes the text
 * bigger or smaller, chooses the paper, and names and colours the tab; with
 * more than one tab they show as small tabs by the window's own.
 *
 *   rio-terminal [-f font.ttf] [-e program [arguments]] */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "canvas.h"
#include "clipboard.h"
#include "effects.h"
#include "keys.h"
#include "look.h"
#include "sessions.h"
#include "text.h"
#include "ui.h"
#include "ui_menu.h"
#include "vt.h"

#define COLS 80 /* a new window's size, in characters */
#define ROWS 24
#define PAD 12 /* clear of the frame and its rounded corners */
#define GLYPHS 224u /* code points 32..255 */
#define COMMAND_MAX 8 /* the program and its arguments */
#define QUIET_POLLS 60u /* after this many polls with no output, poll slower */
#define SCREEN_TOP (UI_CONTENT_TOP + UI_MENU_HEIGHT) /* the menu's bar lies between the tab and the screen */
#define UI_FONT "/usr/share/fonts/inter/Inter-Medium.ttf"
#define ENTRY_PX 14.0f

#define DEFAULT_INK 16u
#define KEYSYM_SHIFT_L 0xffe1u
#define KEYSYM_SHIFT_R 0xffe2u
#define KEYSYM_BACKSPACE 0xff08u
#define KEYSYM_RETURN 0xff0du
#define KEYSYM_ESCAPE 0xff1bu
#define KEYSYM_PAGE_UP 0xff55u
#define KEYSYM_PAGE_DOWN 0xff56u

/* The sixteen colours: mid tones, which read on light paper and on dark. */
static const uint32_t palette[16] = {
    0xff1d2633u, 0xffc0392bu, 0xff1e8449u, 0xffa67c00u, 0xff2f6fc0u, 0xff8e44adu, 0xff148f9eu, 0xff5d6d7eu,
    0xff566573u, 0xffe74c3cu, 0xff27ae60u, 0xffd4a017u, 0xff3498dbu, 0xffaf7ac5u, 0xff17a2b8u, 0xff85929eu,
};

/* The text sizes the menu steps through, and the one a window starts at. */
static const float sizes[] = {11.0f, 13.0f, 15.0f, 17.0f, 20.0f, 24.0f};
#define SIZES (sizeof sizes / sizeof sizes[0])
#define USUAL_SIZE 2u

/* The papers: the window's glass (the desktop's look decides its ink), or a
 * colour of the terminal's own with the ink that reads on it. */
struct paper {
    uint32_t fill; /* UI_PAPER: the glass */
    uint32_t ink;  /* 0: the look's */
};
static const struct paper papers[] = {
    {UI_PAPER, 0}, {0xfff7f3e8u, 0xff1d2633u}, {0xff10161fu, 0xffe6ebf0u}, {0xff0f2a4au, 0xffe6ebf0u}};

/* The colours a tab may carry. */
static const uint32_t tab_colours[] = {0, 0xc0392bu, 0x1e8449u, 0x2f6fc0u, 0xd4a017u, 0x8e44adu};

enum {
    DO_NEW_TAB = 1, DO_CLOSE_TAB, DO_QUIT, DO_BIGGER, DO_SMALLER, DO_USUAL_SIZE, DO_RENAME,
    DO_PAPER = 20,  /* + which paper */
    DO_COLOUR = 40, /* + which tab colour */
};

static struct ui_menu_item terminal_items[] = {
    {"New Tab", DO_NEW_TAB, false}, {"Close Tab", DO_CLOSE_TAB, false}, {NULL, 0, false}, {"Quit", DO_QUIT, false}};
static struct ui_menu_item view_items[] = {
    {"Bigger Text", DO_BIGGER, false}, {"Smaller Text", DO_SMALLER, false}, {"Usual Size", DO_USUAL_SIZE, false},
    {NULL, 0, false},
    {"Glass", DO_PAPER + 0, true}, {"Paper", DO_PAPER + 1, false}, {"Night", DO_PAPER + 2, false},
    {"Deep Blue", DO_PAPER + 3, false}};
static struct ui_menu_item tab_items[] = {
    {"Rename...", DO_RENAME, false}, {NULL, 0, false},
    {"No Colour", DO_COLOUR + 0, true}, {"Red", DO_COLOUR + 1, false}, {"Green", DO_COLOUR + 2, false},
    {"Blue", DO_COLOUR + 3, false}, {"Yellow", DO_COLOUR + 4, false}, {"Purple", DO_COLOUR + 5, false}};
#define PAPER_ITEMS (view_items + 4)
#define COLOUR_ITEMS (tab_items + 2)
static struct ui_menu_title menu_titles[] = {
    {"Terminal", terminal_items, 4}, {"View", view_items, 8}, {"Tab", tab_items, 8}};

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font, ui_font;
    uint8_t *glyph; /* GLYPHS masks of cw x ch alpha, at the size in use */
    uint32_t size;  /* which of sizes[] */
    int32_t cw, ch, base;
    int32_t cols, rows; /* every tab's screen: the window's size in characters */
    uint32_t now;       /* the tab showing */
    uint32_t paper;     /* which of papers[] */
    bool control, shift; /* held */
    bool quit;
    struct ui_menu menu;
    bool renaming; /* the bar is a field taking the tab's new name */
    char entry[SESSION_NAME];
    char *const *command; /* what a new tab runs */
    bool fonts_known;     /* both fonts are the system's: the window can be said as a list */
} t;

/* ── the fonts: each glyph of the screen's drawn once a size ───────────── */

static bool load_font(struct canvas_font *font, const char *path) {
    FILE *f = fopen(path, "rb");
    long n = f != NULL && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    uint8_t *bytes = n > 0 && n < (4L << 20) ? malloc((size_t)n) : NULL;
    bool ok = bytes != NULL && fseek(f, 0, SEEK_SET) == 0 && fread(bytes, 1, (size_t)n, f) == (size_t)n &&
              canvas_font_load(font, bytes, (size_t)n) == 0;
    if (f != NULL) {
        fclose(f);
    }
    if (!ok) {
        free(bytes);
    }
    return ok; /* the bytes stay: the font reads them for as long as it draws */
}

/* Code point `code` (32..255) as UTF-8 into out (3 bytes). */
static void as_utf8(uint32_t code, char *out) {
    if (code < 0x80u) {
        out[0] = (char)code, out[1] = '\0';
    } else {
        out[0] = (char)(0xc0u | (code >> 6)), out[1] = (char)(0x80u | (code & 0x3fu)), out[2] = '\0';
    }
}

/* The glyphs at size `size`, and a character's box with them; false, with
 * the ones there were kept, when there is no memory or no such font. */
static bool make_glyphs(uint32_t size) {
    float px_size = sizes[size];
    int32_t cw = canvas_text_width(&t.font, px_size, "M"), ch = (int32_t)(px_size * 1.3f);
    size_t cell = (size_t)(cw > 0 ? cw : 0) * (size_t)ch;
    uint32_t *px = cell != 0 ? calloc(cell, sizeof *px) : NULL;
    uint8_t *glyph = cell != 0 ? calloc(GLYPHS, cell) : NULL;
    struct canvas one = {px, cw, ch, cw};
    for (uint32_t g = 0; px != NULL && glyph != NULL && g < GLYPHS; g++) {
        char text[3];
        as_utf8(g + 32u, text);
        memset(px, 0, cell * sizeof *px);
        (void)canvas_text(&one, &t.font, 0, (int32_t)px_size, px_size, text, 0xffffffffu);
        for (size_t i = 0; i < cell; i++) {
            glyph[g * cell + i] = (uint8_t)(px[i] >> 24);
        }
    }
    free(px);
    if (px == NULL || glyph == NULL) {
        free(glyph);
        return false;
    }
    free(t.glyph);
    t.glyph = glyph, t.size = size, t.cw = cw, t.ch = ch, t.base = (int32_t)px_size;
    return true;
}

/* ── painting ──────────────────────────────────────────────────────────── */

static struct vt *screen(void) {
    return &session_at(t.now)->vt;
}

static uint32_t paper_fill(void) {
    return papers[t.paper].fill;
}

/* What text is drawn in: the paper's own ink, or on glass the look's. */
static uint32_t paper_ink(void) {
    return papers[t.paper].ink != 0 ? papers[t.paper].ink : look_ink();
}

/* A colour by its number: the default ink, and "black", which is the ink's
 * colour on light paper, are whatever text is drawn in now; the rest read
 * on light and on dark. */
static uint32_t colour(uint32_t index) {
    return index == 0 || index >= DEFAULT_INK ? paper_ink() : palette[index];
}

/* A premultiplied colour at coverage a (0..255). */
static uint32_t at_coverage(uint32_t c, uint32_t a) {
    return (canvas_div255((c >> 24) * a) << 24) | (canvas_div255(((c >> 16) & 255u) * a) << 16) |
           (canvas_div255(((c >> 8) & 255u) * a) << 8) | canvas_div255((c & 255u) * a);
}

static void draw_glyph(struct canvas *c, int32_t x, int32_t y, uint8_t ch, uint32_t ink) {
    const uint8_t *mask = t.glyph + (size_t)(ch - 32u) * (size_t)t.cw * (size_t)t.ch;
    for (int32_t row = 0; row < t.ch; row++) {
        uint32_t *to = c->px + (size_t)(y + row) * (size_t)c->stride + (size_t)x;
        for (int32_t col = 0; col < t.cw; col++) {
            uint32_t a = mask[row * t.cw + col];
            if (a != 0) {
                to[col] = canvas_over(at_coverage(ink, a), to[col]);
            }
        }
    }
}

/* What a reversed cell with no colour of its own is written in: the paper,
 * or on glass something that reads against the ink. */
static uint32_t reversed_ink(void) {
    if (paper_fill() != UI_PAPER) {
        return paper_fill();
    }
    return look_dark() ? 0xff141c2cu : 0xfff4f6f8u;
}

/* A cell's ink and paper: its colours, swapped when reversed or under the cursor. */
static void colours_of(const struct vt_cell *cell, bool cursor, uint32_t *ink, uint32_t *paper) {
    uint32_t fg = colour(cell->fg), bg = cell->bg < 16 ? colour(cell->bg) : paper_fill();
    bool swap = ((cell->attr & VT_REVERSE) != 0) != cursor;
    *ink = swap ? (cell->bg < 16 ? bg : reversed_ink()) : fg;
    *paper = swap ? fg : bg;
}

static void draw_cell(int32_t x, int32_t y) {
    const struct vt *v = screen();
    const struct vt_cell *cell = &v->cell[y][x];
    struct canvas *c = &t.win.canvas;
    struct canvas_rect r = {PAD + x * t.cw, SCREEN_TOP + PAD + y * t.ch, t.cw, t.ch};
    uint32_t ink, paper;
    colours_of(cell, v->cursor_shown && x == v->x && y == v->y, &ink, &paper);
    canvas_fill(c, r, paper);
    if (cell->ch > 32u) {
        draw_glyph(c, r.x, r.y, cell->ch, ink);
    }
    if ((cell->attr & VT_UNDERLINE) != 0) {
        canvas_fill(c, (struct canvas_rect){r.x, r.y + t.base + 2, t.cw, 1}, ink);
    }
}

/* The bar as a field, while the tab is being named. */
static void draw_entry(void) {
    struct canvas *c = &t.win.canvas;
    struct canvas_rect field = {96, UI_CONTENT_TOP + 2, 240, UI_MENU_HEIGHT - 4};
    int32_t end;
    canvas_text(c, &t.ui_font, 14, UI_CONTENT_TOP + 17, ENTRY_PX, "Tab name:", look_ink());
    canvas_round_rect(c, field, 5, look_field(220));
    end = canvas_text(c, &t.ui_font, field.x + 8, UI_CONTENT_TOP + 17, ENTRY_PX, t.entry, look_ink());
    canvas_fill(c, (struct canvas_rect){end + 1, UI_CONTENT_TOP + 5, 1, UI_MENU_HEIGHT - 10}, look_ink());
}

/* The bar's row cleared and drawn: the menu, or the name's field; then the
 * menu's open list over the screen. All of the window is told, a list being
 * anywhere on it. */
static void paint_bar(void) {
    struct canvas *c = &t.win.canvas;
    canvas_fill(c, (struct canvas_rect){0, UI_CONTENT_TOP, c->width, UI_MENU_HEIGHT}, UI_PAPER);
    if (t.renaming) {
        draw_entry();
    } else {
        ui_menu_draw(&t.menu, c);
    }
    ui_damage(&t.ui, &t.win, (struct canvas_rect){0, UI_CONTENT_TOP, c->width, c->height - UI_CONTENT_TOP});
}

/* The rows the screen says changed, painted and told to the server; an open
 * list is drawn again over them. */
static void paint_rows(void) {
    uint64_t dirty = vt_take_dirty(screen());
    for (int32_t y = 0; y < t.rows; y++) {
        if ((dirty >> y) & 1u) {
            for (int32_t x = 0; x < t.cols; x++) {
                draw_cell(x, y);
            }
            ui_damage(&t.ui, &t.win, (struct canvas_rect){PAD, SCREEN_TOP + PAD + y * t.ch, t.cols * t.cw, t.ch});
        }
    }
    if (dirty != 0 && ui_menu_is_open(&t.menu)) {
        paint_bar();
    }
}

/* The window's paper under everything: the glass's veil, and the screen's own colour when it has one. */
static void paint_paper(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, t.win.canvas.width, t.win.canvas.height - UI_CONTENT_TOP};
    canvas_fill(&t.win.canvas, body, UI_PAPER);
    if (paper_fill() != UI_PAPER) {
        canvas_round_rect(&t.win.canvas, (struct canvas_rect){PAD / 2, SCREEN_TOP + PAD / 2, body.w - PAD,
                                                             body.h - UI_MENU_HEIGHT - PAD}, 8, paper_fill());
    }
}

/* All of the window's pixels drawn afresh: its paper, the showing tab's every row, the bar. */
static void paint_all(void) {
    paint_paper();
    screen()->dirty = ~0ull;
    paint_rows();
    paint_bar();
}

/* ── the window said as a list (plan E2.17): nothing rasterised here ───── */

/* Whether the window is said and not painted: asked for (RIO_SAY=2) and both fonts the system's. */
static bool said_only(void) {
    return t.ui.only_wanted && t.fonts_known;
}

/* The colours of the cell at (x, y) of the showing screen. */
static void colours_at(int32_t x, int32_t y, uint32_t *ink, uint32_t *paper) {
    const struct vt *v = screen();
    colours_of(&v->cell[y][x], v->cursor_shown && x == v->x && y == v->y, ink, paper);
}

/* Row y's papers: one fill for each run of cells of one paper. */
static void say_row_papers(struct canvas *c, int32_t y) {
    uint32_t ink, paper = 0, run = 0;
    for (int32_t x = 0, from = 0; x <= t.cols; x++) {
        if (x < t.cols) {
            colours_at(x, y, &ink, &paper);
        }
        if (x == t.cols || (x > from && paper != run)) {
            canvas_fill(c, (struct canvas_rect){PAD + from * t.cw, SCREEN_TOP + PAD + y * t.ch, (x - from) * t.cw, t.ch},
                        run);
            from = x;
        }
        run = paper;
    }
}

/* A run of row y's characters from cell `from`, on the grid, in one ink; nothing for a run of blanks. */
static void say_run(struct canvas *c, int32_t y, int32_t from, const char *text, uint32_t ink) {
    for (const char *at = text; *at != '\0'; at++) {
        if (*at != ' ') {
            (void)canvas_text_pitched(c, &t.font, PAD + from * t.cw, SCREEN_TOP + PAD + y * t.ch + t.base,
                                      sizes[t.size], t.cw, text, ink);
            return;
        }
    }
}

/* Row y's characters: words on the grid for each run of cells of one ink, and the underlines. */
static void say_row_words(struct canvas *c, int32_t y) {
    const struct vt *v = screen();
    char text[2 * VT_COLS_MAX + 1] = "";
    uint32_t ink = 0, paper, run = 0;
    for (int32_t x = 0, from = 0, n = 0; x <= t.cols; x++) {
        if (x < t.cols) {
            colours_at(x, y, &ink, &paper);
        }
        if (x == t.cols || (x > from && ink != run)) {
            say_run(c, y, from, text, run);
            from = x, n = 0;
        }
        if (x < t.cols) {
            as_utf8(v->cell[y][x].ch > 32u ? v->cell[y][x].ch : ' ', text + n);
            n += (int32_t)strlen(text + n), run = ink;
            if ((v->cell[y][x].attr & VT_UNDERLINE) != 0) {
                canvas_fill(c, (struct canvas_rect){PAD + x * t.cw, SCREEN_TOP + PAD + y * t.ch + t.base + 2, t.cw, 1}, ink);
            }
        }
    }
}

/* All of the window's content through the canvas's calls: said, between ui_draw_begin and ui_draw_end. */
static void say_content(void) {
    struct canvas *c = &t.win.canvas;
    paint_paper();
    for (int32_t y = 0; y < t.rows; y++) {
        say_row_papers(c, y);
        say_row_words(c, y);
    }
    canvas_fill(c, (struct canvas_rect){0, UI_CONTENT_TOP, c->width, UI_MENU_HEIGHT}, UI_PAPER);
    if (t.renaming) {
        draw_entry();
    } else {
        ui_menu_draw(&t.menu, c);
    }
}

/* The window said whole. What cannot be said (an open menu's shadow) is painted the old way
 * instead, as pixels the list is told it does not cover. */
static void say_window(void) {
    struct canvas *c = &t.win.canvas;
    (void)vt_take_dirty(screen());
    ui_draw_begin(&t.ui, &t.win);
    say_content();
    if (!ui_draw_end(&t.ui, &t.win)) {
        ui_draw_begin(&t.ui, &t.win);
        (void)canvas_say_cannot(c);
        paint_all();
        (void)ui_draw_end(&t.ui, &t.win);
    }
    ui_damage(&t.ui, &t.win, (struct canvas_rect){0, UI_CONTENT_TOP, c->width, c->height - UI_CONTENT_TOP});
}

/* The bar drawn again. */
static void draw_bar(void) {
    if (said_only()) {
        say_window();
    } else {
        paint_bar();
    }
}

/* The rows the screen says changed, shown. */
static void repaint(void) {
    if (!said_only()) {
        paint_rows();
    } else if (screen()->dirty != 0) {
        say_window();
    }
}

/* All of the window drawn afresh. */
static void redraw(void) {
    if (said_only()) {
        say_window();
    } else {
        paint_all();
    }
}

/* ── tabs ──────────────────────────────────────────────────────────────── */

/* The desktop told the tabs as they are: small tabs once there is more than
 * one, none for a lone one (the window's own tab is it). */
static void tell_tabs(void) {
    bool many = sessions_count() > 1u;
    for (uint32_t i = 0; i < SESSIONS; i++) {
        const struct session *s = session_at(i);
        enum window_tab_state state = !many || !s->used ? TAB_GONE : (i == t.now ? TAB_ACTIVE : TAB_SHOWN);
        ui_window_tab(&t.ui, &t.win, i, state, s->colour, s->name);
    }
}

/* The marks in the menu put on what is so now. */
static void mark_choices(void) {
    for (uint32_t i = 0; i < sizeof papers / sizeof papers[0]; i++) {
        PAPER_ITEMS[i].checked = i == t.paper;
    }
    for (uint32_t i = 0; i < sizeof tab_colours / sizeof tab_colours[0]; i++) {
        COLOUR_ITEMS[i].checked = tab_colours[i] == session_at(t.now)->colour;
    }
}

static void show_tab(uint32_t i) {
    if (session_at(i) == NULL || !session_at(i)->used) {
        return;
    }
    t.now = i;
    mark_choices();
    tell_tabs();
    redraw();
}

static void new_tab(void) {
    int32_t i = session_open(t.command, t.cols, t.rows);
    if (i != SESSION_NONE) {
        show_tab((uint32_t)i);
    }
}

/* Tab i closed; the one beside it shows, and with none left the program
 * ends. */
static void close_tab(uint32_t i) {
    int32_t next = session_beside(i, -1);
    session_close(i);
    if (next == SESSION_NONE) {
        t.quit = true;
    } else if (i == t.now) {
        show_tab((uint32_t)next);
    } else {
        tell_tabs();
    }
}

static void step_tab(int32_t step) {
    int32_t next = session_beside(t.now, step);
    if (next != SESSION_NONE) {
        show_tab((uint32_t)next);
    }
}

/* ── size ──────────────────────────────────────────────────────────────── */

/* Every tab's screen made as many characters as fit in the window as it is. */
static void fit_screens(void) {
    int32_t cols = (t.win.canvas.width - 2 * PAD) / t.cw, rows = (t.win.canvas.height - SCREEN_TOP - 2 * PAD) / t.ch;
    sessions_resize(cols, rows);
    t.cols = screen()->cols, t.rows = screen()->rows;
    redraw();
}

/* The desktop asks for a window of that size (maximized, or put back): the
 * window takes it and the programs on the ptys are told (SIGWINCH). A size
 * too small for a screen, or refused, changes nothing. */
static void take_size(int32_t width, int32_t height) {
    int32_t cols = (width - 2 * PAD) / t.cw, rows = (height - SCREEN_TOP - 2 * PAD) / t.ch;
    if (cols < 20 || rows < 4 || ui_window_resize(&t.ui, &t.win, width, height) != 0) {
        return;
    }
    fit_screens();
}

/* The text at another size, the window staying as large as it is: more or
 * fewer characters fit. A size that leaves too few is not taken. */
static void take_text_size(uint32_t size) {
    uint32_t before = t.size;
    if (size >= SIZES || size == t.size || !make_glyphs(size)) {
        return;
    }
    if ((t.win.canvas.width - 2 * PAD) / t.cw < 20 || (t.win.canvas.height - SCREEN_TOP - 2 * PAD) / t.ch < 4) {
        (void)make_glyphs(before);
        return;
    }
    fit_screens();
}

/* ── the tab's name ────────────────────────────────────────────────────── */

static void begin_rename(void) {
    t.renaming = true;
    snprintf(t.entry, sizeof t.entry, "%s", session_at(t.now)->name);
    draw_bar();
}

/* A key while the name is typed: Return takes it (an empty one is not a
 * name), Escape leaves the old one, the rest edit. */
static void rename_key(uint32_t keysym) {
    size_t n = strlen(t.entry);
    if (keysym == KEYSYM_RETURN && n != 0) {
        snprintf(session_at(t.now)->name, SESSION_NAME, "%s", t.entry);
        tell_tabs();
    }
    if (keysym == KEYSYM_RETURN || keysym == KEYSYM_ESCAPE) {
        t.renaming = false;
    } else if (keysym == KEYSYM_BACKSPACE && n != 0) {
        t.entry[n - 1u] = '\0';
    } else if (keysym >= 0x20u && keysym < 0x7fu && n + 1u < sizeof t.entry) {
        t.entry[n] = (char)keysym, t.entry[n + 1u] = '\0';
    }
    draw_bar();
}

/* ── the menu's choices, keys, the pointer ─────────────────────────────── */

static void set_paper(uint32_t which) {
    t.paper = which;
    mark_choices();
    redraw();
}

static void set_tab_colour(uint32_t which) {
    session_at(t.now)->colour = tab_colours[which];
    mark_choices();
    tell_tabs();
}

static void choose(uint32_t id) {
    if (id >= DO_COLOUR && id < DO_COLOUR + sizeof tab_colours / sizeof tab_colours[0]) {
        set_tab_colour(id - DO_COLOUR);
    } else if (id >= DO_PAPER && id < DO_PAPER + sizeof papers / sizeof papers[0]) {
        set_paper(id - DO_PAPER);
    }
    switch (id) {
    case DO_NEW_TAB: new_tab(); break;
    case DO_CLOSE_TAB: close_tab(t.now); break;
    case DO_QUIT: t.quit = true; break;
    case DO_BIGGER: take_text_size(t.size + 1u); break;
    case DO_SMALLER: take_text_size(t.size - 1u); break; /* below the first it wraps past the last: refused */
    case DO_USUAL_SIZE: take_text_size(USUAL_SIZE); break;
    case DO_RENAME: begin_rename(); break;
    default: break;
    }
}

/* The desktop clipboard's text, typed into the session: its first 4 KiB,
 * which is what goes in one write (a longer one would wait for the program
 * to read, while this program is what reads the program's answer). */
static void paste(void) {
    static char text[4096];
    struct clipboard_area *clipboard = clipboard_open();
    if (clipboard != NULL) {
        session_write(t.now, text, clipboard_take(clipboard, text, sizeof text, NULL));
    }
}

/* Control and Shift with a key, as Konsole has them: T a new tab, W closes
 * this one, V pastes; Control with Page Up and Page Down goes through the
 * tabs. True when the key was one of these. */
static bool shortcut(uint32_t keysym) {
    if (!t.control) {
        return false;
    }
    if (keysym == KEYSYM_PAGE_UP || keysym == KEYSYM_PAGE_DOWN) {
        step_tab(keysym == KEYSYM_PAGE_UP ? -1 : 1);
        return true;
    }
    if (t.shift && (keysym == 'T' || keysym == 't')) {
        new_tab();
        return true;
    }
    if (t.shift && (keysym == 'W' || keysym == 'w')) {
        close_tab(t.now);
        return true;
    }
    if (t.shift && (keysym == 'V' || keysym == 'v')) {
        paste();
        return true;
    }
    return false;
}

/* Whether the key is one that is held with others, noted as it goes. */
static bool modifier(const struct window_event *ev) {
    if (ev->keysym == KEYSYM_CONTROL_L || ev->keysym == KEYSYM_CONTROL_R) {
        t.control = ev->down != 0;
        return true;
    }
    if (ev->keysym == KEYSYM_SHIFT_L || ev->keysym == KEYSYM_SHIFT_R) {
        t.shift = ev->down != 0;
        return true;
    }
    return false;
}

static void on_key(const struct window_event *ev) {
    char bytes[KEYS_BYTES_MAX];
    if (modifier(ev) || ev->down == 0) {
        return;
    }
    if (t.renaming) {
        rename_key(ev->keysym);
    } else if (!shortcut(ev->keysym)) {
        session_write(t.now, bytes, keys_bytes(ev->keysym, t.control, bytes));
    }
}

/* The pointer is the menu's first: a list opening or shutting draws the
 * window again, and a choice is done. */
static void on_pointer(const struct window_event *ev) {
    struct ui_menu_result r = {0};
    if (t.renaming) {
        t.menu.was_down = (ev->buttons & 1u) != 0; /* the button is still followed: the next press must be one */
    } else {
        r = ui_menu_pointer(&t.menu, ev->x, ev->y, ev->buttons);
    }
    if (r.changed) {
        redraw();
    }
    if (r.chosen != 0) {
        choose(r.chosen);
    }
}

static void on_tab(const struct window_event *ev) {
    if (ev->x == (int32_t)WINDOW_TAB_NEW) {
        new_tab();
    } else if (ev->x >= 0) {
        show_tab((uint32_t)ev->x);
    }
}

/* One event done; false when it ends the program. */
static bool on_event(const struct window_event *ev) {
    switch (ev->kind) {
    case EV_CLOSE: return false;
    case EV_KEY: on_key(ev); break;
    case EV_POINTER: on_pointer(ev); break;
    case EV_TAB: on_tab(ev); break;
    case EV_CONFIGURE: take_size(ev->x, ev->y); break;
    case EV_LOOK: redraw(); break; /* light or dark changed: every character in the new ink */
    default: break;
    }
    return true;
}

/* Every tab fed what its program wrote; one whose program ended is closed.
 * How many bytes came for all of them. */
static int pump_all(void) {
    int total = 0;
    sessions_reap();
    for (uint32_t i = 0; i < SESSIONS && !t.quit; i++) {
        int came = session_at(i)->used ? session_pump(i) : 0;
        if (came < 0) {
            close_tab(i);
        } else {
            total += came;
        }
    }
    return total;
}

/* Until the window is closed, the server goes, or the last tab ends. */
static void run(void) {
    struct window_event ev;
    uint32_t quiet = 0;
    while (!t.quit) {
        int got = ui_next_event(&t.ui, &ev, quiet > QUIET_POLLS ? 40 : 8);
        if (got < 0 || (got == 1 && !on_event(&ev))) {
            return;
        }
        quiet = got == 1 && ev.kind == EV_KEY ? 0 : quiet;
        if (t.quit) {
            return;
        }
        quiet = pump_all() > 0 ? 0 : quiet + 1u;
        if (!t.quit) {
            repaint();
        }
    }
}

static bool open_window(void) {
    int32_t w = COLS * t.cw + 2 * PAD, h = SCREEN_TOP + ROWS * t.ch + 2 * PAD;
    if (ui_connect(&t.ui) != 0 || ui_window_open(&t.ui, &t.win, w, h, "Terminal") != 0) {
        return false;
    }
    ui_window_resizable(&t.ui, &t.win);
    ui_menu_init(&t.menu, &t.ui_font, UI_CONTENT_TOP, menu_titles, sizeof menu_titles / sizeof menu_titles[0]);
    t.cols = COLS, t.rows = ROWS;
    return true;
}

static void close_everything(void) {
    for (uint32_t i = 0; i < SESSIONS; i++) {
        session_close(i);
    }
    ui_window_close(&t.ui, &t.win);
    ui_disconnect(&t.ui);
}

int main(int argc, char **argv) {
    static char shell[] = "/bin/sh";
    static char *command[COMMAND_MAX + 1] = {shell, NULL};
    const char *font = "/usr/share/fonts/go/Go-Mono.ttf";
    int c, first;
    while ((c = getopt(argc, argv, "f:e:")) != -1) {
        switch (c) {
        case 'f': font = optarg; break;
        case 'e': command[0] = optarg; break;
        default: fprintf(stderr, "usage: rio-terminal [-f font.ttf] [-e program [arguments]]\n"); return 2;
        }
    }
    for (int i = 1; i < COMMAND_MAX && optind < argc; i++) {
        command[i] = argv[optind++], command[i + 1] = NULL; /* the program's own arguments */
    }
    t.command = command;
    if (!load_font(&t.font, font) || !load_font(&t.ui_font, UI_FONT)) {
        fprintf(stderr, "rio-terminal: no font at %s or %s\n", font, UI_FONT);
        return 1;
    }
    t.fonts_known = canvas_font_is(&t.font, font) && canvas_font_is(&t.ui_font, UI_FONT);
    if (!make_glyphs(USUAL_SIZE) || !open_window() || (first = session_open(command, COLS, ROWS)) == SESSION_NONE) {
        fprintf(stderr, "rio-terminal: %s\n", strerror(errno));
        return 1;
    }
    show_tab((uint32_t)first);
    run();
    close_everything();
    return 0;
}
