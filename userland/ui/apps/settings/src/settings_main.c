/* rio-settings — System Settings (plan E4.13; Matt, 2026-12-23): a list of
 * views on the left, each with its icon, and the chosen one on the right:
 * the desktop's own settings (which displayd applies as they change), and
 * what the running system says of its display, network, storage, sound,
 * itself and its updates (panes.h). A window of libui, which the desktop may
 * resize.
 *
 *   rio-settings */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "look.h"
#include "canvas.h"
#include "effects.h"
#include "icons.h"
#include "padview.h"
#include "panes.h"
#include "text.h"
#include "ui.h"

#define START_WIDTH 880  /* four thumbnails side by side */
#define START_HEIGHT 640 /* the Desktop view with three rows of them fits */
#define WIDTH (s.win.canvas.width) /* the window as it is now */
#define HEIGHT (s.win.canvas.height)
#define SIDE_W (s.only != NULL ? 0 : 204) /* the list of views; the mixer has none */
#define MIXER_WIDTH 400
#define MIXER_HEIGHT 340
#define SIDE_ROW 40
#define SIDE_TOP (UI_CONTENT_TOP + 12)
#define PAD 26
#define VIEW_X (SIDE_W + PAD)
#define HEAD_Y (UI_CONTENT_TOP + 44)
#define ROWS_Y (UI_CONTENT_TOP + 100) /* the first row's top */
#define VALUE_X (VIEW_X + 190)        /* where a row's value or control starts */
#define FACT_ROW 34
#define FACT_BAR_ROW 52 /* a fact with a bar under it */
#define SET_ROW 44      /* a select, a switch or a button */
#define SLIDER_ROW 62
#define BESIDE_ROW 36    /* a slider beside its label */
#define BESIDE_VALUE_W 84 /* the room after such a slider for its value */
#define BOX_H 28        /* a select's or a button's height */
#define SELECT_W 220
#define OPTION_ROW 28
#define SWITCH_W 46
#define SWITCH_H 24
#define THUMB_GAP 14
#define THUMB_NAME 24  /* a thumbnail's name under it */
#define THUMBS_HEAD 30 /* the row's own name above the thumbnails */
#define LIST_HEAD 28
#define LIST_ROW 28
#define LIST_ROWS 9    /* the lines of a long list shown at once */
#define WHEEL_UP 8u    /* the pointer's wheel, as buttons 4 and 5 */
#define WHEEL_DOWN 16u
#define CHART_BAR_Y 30   /* the bar's top under the row's name */
#define CHART_BAR_H 22
#define CHART_PART_ROW 26 /* a part's line under the bar */
#define NO_ROW UINT32_MAX
#define PAPER UI_PAPER
#define INK (s.dim ? look_grey() : look_ink()) /* a dim row is all in grey */
#define GREY look_grey()
#define ACCENT (s.dim ? TRACK : (look_dark() ? 0xff5fa8d3u : 0xff2d6f93u))
#define TRACK (look_dark() ? 0xff48546cu : 0xffc9d2dau)
#define BOX look_field(200)
#define BOX_EDGE canvas_rgba(120, 135, 150, 90)
#define SIDE_TINT canvas_rgba(80, 100, 130, 22)
#define LIT canvas_rgba(60, 130, 210, 70)
#define PAD_BODY (look_dark() ? 0xff2b3446u : 0xffdfe5ebu)  /* the controller's body */
#define PAD_PLATE (look_dark() ? 0xff48546cu : 0xffb9c4ceu) /* a button nobody holds */
#define PAD_GLOW canvas_rgba(60, 150, 235, 90)
#define PAD_KNOB 11       /* a stick's knob: its radius */
#define PAD_KNOB_REACH 13 /* how far it travels in its well */
#define REFRESH_MS 2000 /* the rows are read again this often */

static struct {
    struct ui ui;
    struct ui_window win;
    struct canvas_font font;
    uint8_t *font_bytes;
    uint32_t chosen; /* the view shown */
    struct control row[CONTROLS_MAX]; /* its rows, as last filled or set */
    uint32_t rows;
    uint32_t open;    /* the select whose list is open; NO_ROW: none */
    uint32_t sliding; /* the slider being dragged; NO_ROW: none */
    uint32_t editing; /* the text field being typed in; NO_ROW: none */
    const struct pane *only; /* the one view this window is (the mixer); NULL: the list of views */
    uint32_t list_first; /* the first line shown of the view's long list */
    uint32_t first;      /* the first row shown: the wheel moves a view that is longer than the window */
    uint32_t buttons;
    bool dim; /* the row being drawn is a dim one */
} s;

static bool load_font(const char *path) {
    FILE *file = fopen(path, "rb");
    long n = file != NULL && fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    bool ok = n > 0 && n < (4L << 20) && fseek(file, 0, SEEK_SET) == 0 && (s.font_bytes = malloc((size_t)n)) != NULL &&
              fread(s.font_bytes, 1, (size_t)n, file) == (size_t)n &&
              canvas_font_load(&s.font, s.font_bytes, (size_t)n) == 0;
    if (file != NULL) {
        fclose(file);
    }
    return ok;
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static void say(int32_t x, int32_t y, float px, const char *text, canvas_color ink) {
    canvas_text(&s.win.canvas, &s.font, x, y, px, text, ink);
}

/* The list of views down the left, the chosen one picked out. */
/* The view shown: the one chosen in the list, or the only one there is. */
static const struct pane *shown(void) {
    uint32_t count = 0;
    return s.only != NULL ? s.only : &panes(&count)[s.chosen];
}

static void draw_side(void) {
    uint32_t count = 0;
    const struct pane *p = panes(&count);
    struct canvas *c = &s.win.canvas;
    if (s.only != NULL) {
        return;
    }
    canvas_fill_over(c, (struct canvas_rect){0, UI_CONTENT_TOP, SIDE_W, HEIGHT - UI_CONTENT_TOP}, SIDE_TINT);
    for (uint32_t i = 0; i < count; i++) {
        int32_t y = SIDE_TOP + (int32_t)i * SIDE_ROW;
        if (i == s.chosen) {
            canvas_round_rect(c, (struct canvas_rect){8, y, SIDE_W - 16, SIDE_ROW - 4}, 9, LIT);
        }
        icon_draw(c, p[i].icon, 18, y + 6, 24);
        say(52, y + 24, 15.0f, p[i].name, INK);
    }
}

/* ── the rows ──────────────────────────────────────────────────────────── */

/* The chosen view's rows read again from the system. */
static void fill(void) {
    const struct pane *p = shown();
    s.rows = p->fill != NULL ? p->fill(s.row) : 0;
    s.rows = s.rows > CONTROLS_MAX ? CONTROLS_MAX : s.rows;
    s.first = s.first < s.rows ? s.first : 0;
    for (uint32_t i = 0; i < s.rows; i++) {
        if (s.row[i].kind == CONTROL_LIST && s.list_first >= s.row[i].items) {
            s.list_first = 0; /* the list grew shorter than where it was looked at */
        }
    }
}

/* How many thumbnails stand side by side in the view as wide as it is. */
static int32_t thumbs_a_row(void) {
    int32_t n = (WIDTH - VIEW_X - PAD + THUMB_GAP) / (THUMB_W + THUMB_GAP);
    return n < 1 ? 1 : n;
}

/* How many lines of a long list are shown at once. */
static int32_t list_lines(const struct control *c) {
    return c->lines != 0 ? (int32_t)c->lines : LIST_ROWS;
}

static int32_t row_height(const struct control *c) {
    switch (c->kind) {
    case CONTROL_THUMBS:
        return THUMBS_HEAD + ((int32_t)c->options + thumbs_a_row() - 1) / thumbs_a_row() * (THUMB_H + THUMB_NAME + THUMB_GAP);
    case CONTROL_LIST:
        return LIST_HEAD + list_lines(c) * LIST_ROW + 12;
    case CONTROL_FACT:
        return c->share >= 0 ? FACT_BAR_ROW : FACT_ROW;
    case CONTROL_CHART:
        return CHART_BAR_Y + CHART_BAR_H + 14 + (int32_t)c->parts * CHART_PART_ROW + 10;
    case CONTROL_SLIDER:
        return c->beside ? BESIDE_ROW : SLIDER_ROW;
    case CONTROL_PAD:
        return PADVIEW_H + 24;
    default:
        return SET_ROW;
    }
}

/* Row i's top in the window, for a row that is shown (from s.first on). */
static int32_t row_top(uint32_t i) {
    int32_t y = ROWS_Y;
    for (uint32_t k = s.first; k < i && k < s.rows; k++) {
        y += row_height(&s.row[k]);
    }
    return y;
}

/* Where row i's control is: a select's box, a switch, a button, a slider's track. */
static struct canvas_rect control_box(uint32_t i) {
    const struct control *c = &s.row[i];
    int32_t y = row_top(i);
    switch (c->kind) {
    case CONTROL_SELECT:
        return (struct canvas_rect){VALUE_X, y + 4, SELECT_W, BOX_H};
    case CONTROL_SWITCH:
        return (struct canvas_rect){WIDTH - PAD - SWITCH_W, y + 6, SWITCH_W, SWITCH_H};
    case CONTROL_BUTTON:
        return (struct canvas_rect){VIEW_X, y + 8, canvas_text_width(&s.font, 14.0f, c->label) + 32, BOX_H};
    case CONTROL_SLIDER:
        return c->beside ? (struct canvas_rect){VALUE_X, y + 15, WIDTH - VALUE_X - PAD - BESIDE_VALUE_W, 4}
                         : (struct canvas_rect){VIEW_X, y + 38, WIDTH - VIEW_X - PAD, 4};
    case CONTROL_FIELD:
        return (struct canvas_rect){VALUE_X, y + 4, WIDTH - VALUE_X - PAD, BOX_H};
    default:
        return (struct canvas_rect){0, 0, 0, 0};
    }
}

/* A fact: its label and its value beside it; one with no label is a line
 * the view has to say, and has the whole width from the left. */
static void draw_fact(const struct control *c, int32_t y) {
    int32_t room = WIDTH - VALUE_X - PAD;
    say(VIEW_X, y + 16, 13.0f, c->label, GREY);
    say(c->label[0] != '\0' ? VALUE_X : VIEW_X, y + 16, 14.0f, c->value, INK);
    if (c->share >= 0 && room >= 40) {
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){VALUE_X, y + 28, room, 8}, 4, TRACK);
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){VALUE_X, y + 28, room * c->share / 100 < 8 ? 8 : room * c->share / 100, 8}, 4, ACCENT);
    }
}

/* A chart part's colour: the same in both looks but the free part, which is
 * the bar's own ground. */
static uint32_t tone_colour(enum chart_tone tone) {
    static const uint32_t colour[] = {[TONE_USED] = 0xff3d86c6u, [TONE_CACHE] = 0xff4caf7du, [TONE_DIRTY] = 0xffe0a03au,
                                      [TONE_DEVICES] = 0xff8a6fc2u};
    return tone == TONE_FREE ? TRACK : colour[tone];
}

static uint64_t chart_whole(const struct control *c) {
    uint64_t whole = 0;
    for (uint32_t k = 0; k < c->parts; k++) {
        whole += c->part[k].amount;
    }
    return whole;
}

/* The bar: each part as wide as its share, a part that is there at all at
 * least 3 pixels so that it can be seen. */
static void draw_chart_bar(const struct control *c, int32_t y, uint64_t whole) {
    int32_t x = VIEW_X, room = WIDTH - VIEW_X - PAD;
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){x, y, room, CHART_BAR_H}, 6, TRACK);
    for (uint32_t k = 0; k < c->parts && whole != 0; k++) {
        int32_t w = (int32_t)((uint64_t)room * c->part[k].amount / whole);
        w = c->part[k].amount != 0 && w < 3 ? 3 : w;
        w = x + w > VIEW_X + room ? VIEW_X + room - x : w;
        if (w > 0 && c->part[k].tone != TONE_FREE) {
            canvas_round_rect(&s.win.canvas, (struct canvas_rect){x, y, w, CHART_BAR_H}, w >= 12 ? 6 : 1, tone_colour(c->part[k].tone));
        }
        x += w;
    }
}

/* One part under the bar: its colour, its name, its amount and share, and
 * what it is. */
static void draw_chart_part(const struct chart_part *p, int32_t y, uint64_t whole) {
    char size[24], amount[48];
    facts_size(p->amount, size, sizeof size);
    snprintf(amount, sizeof amount, "%s  (%d%%)", size, (int)facts_share(p->amount, whole));
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){VIEW_X, y + 5, 12, 12}, 3, tone_colour(p->tone));
    say(VIEW_X + 22, y + 16, 14.0f, p->name, INK);
    say(VALUE_X + 40, y + 16, 14.0f, amount, INK);
    say(VALUE_X + 190, y + 16, 12.0f, p->note, GREY);
}

static void draw_chart(const struct control *c, int32_t y) {
    uint64_t whole = chart_whole(c);
    say(VIEW_X, y + 18, 13.0f, c->label, GREY);
    draw_chart_bar(c, y + CHART_BAR_Y, whole);
    for (uint32_t k = 0; k < c->parts; k++) {
        draw_chart_part(&c->part[k], y + CHART_BAR_Y + CHART_BAR_H + 14 + (int32_t)k * CHART_PART_ROW, whole);
    }
}

/* A box with a hairline round it: a select's, a button's. */
static void draw_box(struct canvas_rect b) {
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){b.x - 1, b.y - 1, b.w + 2, b.h + 2}, 8, BOX_EDGE);
    canvas_round_rect(&s.win.canvas, b, 7, BOX);
}

/* A select, closed: what is chosen, and a mark that there is more. */
static void draw_select(const struct control *c, struct canvas_rect b) {
    const float mark[6] = {(float)(b.x + b.w - 20), (float)(b.y + 11), (float)(b.x + b.w - 10), (float)(b.y + 11),
                           (float)(b.x + b.w - 15), (float)(b.y + 18)};
    draw_box(b);
    say(b.x + 10, b.y + 19, 14.0f, c->chosen < c->options ? c->option[c->chosen] : "", INK);
    canvas_triangle(&s.win.canvas, mark, c->options > 1 ? GREY : TRACK);
}

static void draw_switch(struct canvas_rect b, bool on) {
    canvas_round_rect(&s.win.canvas, b, SWITCH_H / 2, on ? ACCENT : TRACK);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){on ? b.x + SWITCH_W - SWITCH_H + 3 : b.x + 3, b.y + 3, SWITCH_H - 6, SWITCH_H - 6},
                      (SWITCH_H - 6) / 2, 0xffffffffu);
}

static void draw_slider(struct canvas_rect t, int32_t level) {
    int32_t knob = t.w * level / 100;
    canvas_round_rect(&s.win.canvas, t, 2, TRACK);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){t.x, t.y, knob, 4}, 2, ACCENT);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){t.x + knob - 8, t.y - 6, 16, 16}, 8, ACCENT);
}

/* A slider's row: its name over the track, or (`beside`) before it with
 * the value said after it. */
static void draw_slider_row(const struct control *c, struct canvas_rect t, int32_t y) {
    say(VIEW_X, y + 20, c->beside ? 14.0f : 15.0f, c->label, INK);
    draw_slider(t, c->level);
    if (c->beside) {
        say(t.x + t.w + 16, y + 20, 13.0f, c->value, GREY);
    }
}

/* A text field: its text (the end of it, when it is longer than the box),
 * and a caret after it while it is being typed in. A secret one shows a
 * mark for each character. */
static void draw_field(const struct control *c, struct canvas_rect b, bool editing) {
    char marks[FACT_VALUE];
    const char *text = c->value;
    int32_t room = b.w - 22, w;
    if (c->secret) {
        size_t n = strlen(c->value);
        memset(marks, '*', n);
        marks[n] = '\0';
        text = marks;
    }
    draw_box(b);
    while (*text != '\0' && canvas_text_width(&s.font, 14.0f, text) > room) {
        text++;
    }
    w = canvas_text_width(&s.font, 14.0f, text);
    say(b.x + 10, b.y + 19, 14.0f, text, INK);
    if (editing) {
        canvas_fill(&s.win.canvas, (struct canvas_rect){b.x + 11 + w, b.y + 6, 2, BOX_H - 12}, ACCENT);
    }
}

static struct canvas_rect thumb_box(uint32_t i, uint32_t k) {
    int32_t per = thumbs_a_row();
    return (struct canvas_rect){VIEW_X + (int32_t)(k % (uint32_t)per) * (THUMB_W + THUMB_GAP),
                                row_top(i) + THUMBS_HEAD + (int32_t)(k / (uint32_t)per) * (THUMB_H + THUMB_NAME + THUMB_GAP),
                                THUMB_W, THUMB_H};
}

/* The thumbnails: each small picture with its name under it, the chosen one
 * ringed; one with no picture is a folder to open. */
static void draw_thumbs(uint32_t i) {
    const struct control *c = &s.row[i];
    say(VIEW_X, row_top(i) + 18, 15.0f, c->label, INK);
    for (uint32_t k = 0; k < c->options; k++) {
        struct canvas_rect b = thumb_box(i, k);
        int32_t w = canvas_text_width(&s.font, 12.0f, c->option[k]);
        if (k == c->chosen) {
            canvas_round_rect(&s.win.canvas, (struct canvas_rect){b.x - 4, b.y - 4, b.w + 8, b.h + 8}, 7, ACCENT);
        }
        if (c->thumb[k] != NULL) {
            canvas_draw(&s.win.canvas, b.x, b.y, c->thumb[k], (struct canvas_rect){0, 0, THUMB_W, THUMB_H}, 255);
        } else {
            canvas_round_rect(&s.win.canvas, b, 5, BOX);
            icon_draw(&s.win.canvas, ICON_FOLDER, b.x + b.w / 2 - 20, b.y + b.h / 2 - 20, 40);
        }
        say(b.x + (b.w - w) / 2, b.y + b.h + 16, 12.0f, c->option[k], k == c->chosen ? INK : GREY);
    }
}

/* Where row i's long list shows its lines. */
static struct canvas_rect list_area(uint32_t i) {
    return (struct canvas_rect){VIEW_X, row_top(i) + LIST_HEAD, WIDTH - VIEW_X - PAD, list_lines(&s.row[i]) * LIST_ROW + 8};
}

/* A long list: its name, and the lines from the first shown on, a folder or
 * a thing with its icon; the chosen line picked out when the list marks it.
 * An empty one says so, in the view's words when it has some. */
static void draw_long_list(uint32_t i) {
    const struct control *c = &s.row[i];
    struct canvas_rect a = list_area(i);
    enum icon thing = c->item_icon != ICON_NONE ? c->item_icon : ICON_TEXT;
    say(VIEW_X, row_top(i) + 18, 15.0f, c->label, INK);
    draw_box(a);
    for (uint32_t k = 0; k < (uint32_t)list_lines(c) && s.list_first + k < c->items; k++) {
        const struct list_item *item = &c->item[s.list_first + k];
        int32_t y = a.y + 4 + (int32_t)k * LIST_ROW;
        if (c->marked && s.list_first + k == c->chosen && !c->dim) {
            canvas_round_rect(&s.win.canvas, (struct canvas_rect){a.x + 4, y, a.w - 8, LIST_ROW}, 6, LIT);
        }
        icon_draw(&s.win.canvas, item->folder ? ICON_FOLDER : thing, a.x + 10, y + 4, 20);
        say(a.x + 40, y + 19, 14.0f, item->name, INK);
    }
    if (c->items == 0) {
        say(a.x + 12, a.y + 23, 13.0f, c->value[0] != '\0' ? c->value : "Nothing here to choose.", GREY);
    }
}

/* A row that is its name and one control beside or under it. */
static void draw_named_control(const struct control *c, struct canvas_rect b, int32_t y, bool editing) {
    switch (c->kind) {
    case CONTROL_SELECT:
        say(VIEW_X, y + 23, 14.0f, c->label, INK);
        draw_select(c, b);
        return;
    case CONTROL_SWITCH:
        say(VIEW_X, y + 23, 15.0f, c->label, INK);
        draw_switch(b, c->level != 0);
        return;
    case CONTROL_SLIDER:
        draw_slider_row(c, b, y);
        return;
    case CONTROL_FIELD:
        say(VIEW_X, y + 23, 14.0f, c->label, INK);
        draw_field(c, b, editing);
        return;
    default:
        draw_box(b); /* a button: its name is its face */
        say(b.x + 16, b.y + 19, 14.0f, c->label, INK);
        return;
    }
}

/* One part of the controller's picture: lit in the accent with a glow
 * round it while it is held, a quiet plate otherwise; a trigger fills as
 * far as it is pulled, a stick's knob stands where the stick is. */
static void draw_pad_part(const struct padview_part *p, const struct pad_state *st, int32_t x, int32_t y) {
    struct canvas_rect b = {x + p->x, y + p->y, p->w, p->h};
    int32_t radius = p->h / 2 < p->w / 2 ? p->h / 2 : p->w / 2, dx, dy;
    bool lit = padview_lit(p, st);
    if (lit) {
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){b.x - 5, b.y - 5, b.w + 10, b.h + 10}, radius + 5, PAD_GLOW);
    }
    canvas_round_rect(&s.win.canvas, b, radius, lit && p->kind != PADVIEW_TRIGGER ? ACCENT : PAD_PLATE);
    if (p->kind == PADVIEW_TRIGGER) {
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){b.x, b.y, b.w * padview_pull(p, st) / 100, b.h}, radius, ACCENT);
    }
    if (p->kind == PADVIEW_STICK) {
        padview_knob(p, st, PAD_KNOB_REACH, &dx, &dy);
        canvas_round_rect(&s.win.canvas, (struct canvas_rect){b.x + b.w / 2 - PAD_KNOB + dx, b.y + b.h / 2 - PAD_KNOB + dy, 2 * PAD_KNOB, 2 * PAD_KNOB},
                          PAD_KNOB, lit ? 0xffffffffu : GREY);
    }
    if (p->label != NULL) {
        say(b.x + (b.w - canvas_text_width(&s.font, 12.0f, p->label)) / 2, b.y + b.h / 2 + 4, 12.0f, p->label, lit ? 0xffffffffu : INK);
    }
}

/* A controller's picture: its body, then each part as the pad has it. */
static void draw_pad(const struct control *c, int32_t y) {
    uint32_t count;
    const struct padview_part *part = padview_parts(&count);
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){VIEW_X + 10, y + PADVIEW_BODY_Y, PADVIEW_W - 20, PADVIEW_H - PADVIEW_BODY_Y - 6}, 70, PAD_BODY);
    for (uint32_t i = 0; i < count; i++) {
        draw_pad_part(&part[i], c->pad, VIEW_X, y);
    }
}

static void draw_row_as_it_is(uint32_t i) {
    const struct control *c = &s.row[i];
    int32_t y = row_top(i);
    switch (c->kind) {
    case CONTROL_FACT:
        draw_fact(c, y);
        return;
    case CONTROL_THUMBS:
        draw_thumbs(i);
        return;
    case CONTROL_LIST:
        draw_long_list(i);
        return;
    case CONTROL_CHART:
        draw_chart(c, y);
        return;
    case CONTROL_PAD:
        draw_pad(c, y);
        return;
    default:
        draw_named_control(c, control_box(i), y, i == s.editing);
        return;
    }
}

/* Row i drawn: a dim one all in grey. */
static void draw_row(uint32_t i) {
    s.dim = s.row[i].dim;
    draw_row_as_it_is(i);
    s.dim = false;
}

/* The open select's list, over the rows under it. */
static struct canvas_rect list_box(void) {
    struct canvas_rect b = control_box(s.open);
    return (struct canvas_rect){b.x, b.y + BOX_H + 4, b.w, (int32_t)s.row[s.open].options * OPTION_ROW + 8};
}

static void draw_list(void) {
    const struct control *c = &s.row[s.open];
    struct canvas_rect l = list_box();
    canvas_round_rect(&s.win.canvas, (struct canvas_rect){l.x - 1, l.y - 1, l.w + 2, l.h + 2}, 8, BOX_EDGE);
    canvas_round_rect(&s.win.canvas, l, 7, look_dark() ? 0xff26304au : 0xfff7f9fbu);
    for (uint32_t i = 0; i < c->options; i++) {
        int32_t y = l.y + 4 + (int32_t)i * OPTION_ROW;
        if (i == c->chosen) {
            canvas_round_rect(&s.win.canvas, (struct canvas_rect){l.x + 4, y, l.w - 8, OPTION_ROW}, 6, LIT);
        }
        say(l.x + 10, y + 19, 14.0f, c->option[i], INK);
    }
}

/* Whether the view's last row ends below the window's foot. */
static bool rows_go_on_below(void) {
    return s.rows != 0 && row_top(s.rows - 1u) + row_height(&s.row[s.rows - 1u]) > HEIGHT;
}

/* Small marks at the view's right edge where the wheel has more rows to
 * bring: above the first one shown, below the foot. */
static void draw_more_marks(void) {
    float x = (float)(WIDTH - 16), top = (float)(ROWS_Y - 14), foot = (float)(HEIGHT - 8);
    const float above[6] = {x - 5.0f, top + 6.0f, x + 5.0f, top + 6.0f, x, top};
    const float below[6] = {x - 5.0f, foot - 6.0f, x + 5.0f, foot - 6.0f, x, foot};
    if (s.first > 0) {
        canvas_triangle(&s.win.canvas, above, GREY);
    }
    if (rows_go_on_below()) {
        canvas_triangle(&s.win.canvas, below, GREY);
    }
}

/* The chosen view: its heading, what it is about, its rows, an open list. */
static void draw_view(void) {
    const struct pane *p = shown();
    say(VIEW_X, HEAD_Y, 22.0f, p->name, INK);
    say(VIEW_X, HEAD_Y + 24, 13.0f, p->about, GREY);
    for (uint32_t i = s.first; i < s.rows && row_top(i) < HEIGHT; i++) { /* a row past the foot is cut by the canvas */
        draw_row(i);
    }
    draw_more_marks();
    if (s.open < s.rows) {
        draw_list();
    }
}

static void draw(void) {
    struct canvas_rect body = {0, UI_CONTENT_TOP, WIDTH, HEIGHT - UI_CONTENT_TOP};
    do {
        ui_draw_begin(&s.ui, &s.win);
        canvas_fill(&s.win.canvas, body, PAPER);
        draw_side();
        draw_view();
    } while (!ui_draw_end(&s.ui, &s.win));
    ui_damage(&s.ui, &s.win, body);
}

/* ── events ────────────────────────────────────────────────────────────── */

static bool inside(struct canvas_rect r, int32_t x, int32_t y, int32_t grow) {
    return x >= r.x - grow && x < r.x + r.w + grow && y >= r.y - grow && y < r.y + r.h + grow;
}

/* Row i was set by the person: its view acts, and the rows are read again. */
static void set(uint32_t i) {
    const struct pane *p = shown();
    if (p->act != NULL) {
        p->act(&s.row[i]);
    }
    fill();
    draw();
}

/* A press with a select's list open: on an option, that is chosen; anywhere,
 * the list closes. */
static void press_in_list(int32_t x, int32_t y) {
    struct canvas_rect l = list_box();
    uint32_t i = s.open, option = (uint32_t)((y - l.y - 4) / OPTION_ROW);
    bool on = inside(l, x, y, 0) && y >= l.y + 4 && option < s.row[i].options;
    bool changed = on && option != s.row[i].chosen;
    s.open = NO_ROW;
    if (changed) {
        s.row[i].chosen = option;
        set(i);
    } else {
        draw();
    }
}

/* A press on row i's thumbnails: the one under it is chosen. True when it
 * was on one. */
static bool press_a_thumb(uint32_t i, int32_t x, int32_t y) {
    for (uint32_t k = 0; k < s.row[i].options; k++) {
        if (inside(thumb_box(i, k), x, y, 3)) {
            s.row[i].chosen = k;
            set(i);
            return true;
        }
    }
    return false;
}

/* A press on row i's long list: the line under it is chosen, and the list
 * (which the view may fill anew) is shown from its top again. */
static bool press_a_line(uint32_t i, int32_t x, int32_t y) {
    struct canvas_rect a = list_area(i);
    uint32_t line = s.list_first + (uint32_t)((y - a.y - 4) / LIST_ROW);
    if (!inside(a, x, y, 0) || y < a.y + 4 || line >= s.row[i].items) {
        return false;
    }
    s.row[i].chosen = line;
    s.list_first = s.row[i].marked ? s.list_first : 0; /* a list that keeps its choice stays where it is */
    set(i);
    return true;
}

/* The wheel over a view without a long list: its rows move by one, while
 * there are rows above the first shown or below the foot. Not during a
 * drag (the slider would move from under the pointer). */
static void wheel_the_rows(uint32_t buttons) {
    bool up = (buttons & WHEEL_UP) != 0;
    bool more = up ? s.first > 0 : rows_go_on_below() && s.first + 1u < s.rows;
    if (s.sliding < s.rows || !more) {
        return;
    }
    s.first = up ? s.first - 1u : s.first + 1u;
    s.open = NO_ROW;
    draw();
}

/* The wheel over a long list: its lines move by three; anywhere else, the
 * view's rows move. */
static void wheel(uint32_t buttons, int32_t x, int32_t y) {
    for (uint32_t i = s.first; i < s.rows; i++) {
        uint32_t lines = (uint32_t)list_lines(&s.row[i]), most = s.row[i].items > lines ? s.row[i].items - lines : 0;
        if (s.row[i].kind != CONTROL_LIST || !inside(list_area(i), x, y, 0)) {
            continue;
        }
        if ((buttons & WHEEL_UP) != 0) {
            s.list_first = s.list_first > 3u ? s.list_first - 3u : 0;
        } else {
            s.list_first = s.list_first + 3u < most ? s.list_first + 3u : most;
        }
        draw();
        return;
    }
    wheel_the_rows(buttons);
}

/* A fresh press on the view's rows: a select opens, a switch flips, a button
 * acts, a slider starts being dragged, a thumbnail or a line is chosen. */
static void press_on_rows(int32_t x, int32_t y) {
    for (uint32_t i = s.first; i < s.rows; i++) {
        struct control *c = &s.row[i];
        if (c->dim) {
            continue;
        }
        if ((c->kind == CONTROL_THUMBS && press_a_thumb(i, x, y)) || (c->kind == CONTROL_LIST && press_a_line(i, x, y))) {
            return;
        }
        if (c->kind == CONTROL_FACT || c->kind == CONTROL_CHART || !inside(control_box(i), x, y, c->kind == CONTROL_SLIDER ? 10 : 2)) {
            continue;
        }
        if (c->kind == CONTROL_SELECT && c->options > 1) {
            s.open = i;
            draw();
        } else if (c->kind == CONTROL_SWITCH) {
            c->level = c->level != 0 ? 0 : 1;
            set(i);
        } else if (c->kind == CONTROL_BUTTON) {
            set(i);
        } else if (c->kind == CONTROL_SLIDER) {
            s.sliding = i;
        } else if (c->kind == CONTROL_FIELD) {
            s.editing = i;
            draw();
        }
        return;
    }
}

/* ── typing in a text field ─────────────────────────────────────────────── */

#define KEY_BACKSPACE 0xff08u
#define KEY_TAB 0xff09u
#define KEY_RETURN 0xff0du
#define KEY_ESCAPE 0xff1bu
#define KEY_PAGE_UP 0xff55u
#define KEY_PAGE_DOWN 0xff56u

/* The field being typed in is left: its text given back as the system has
 * it (a press elsewhere, Escape). */
static void stop_editing(void) {
    if (s.editing < s.rows) {
        s.editing = NO_ROW;
        fill();
        draw();
    }
}

/* The field being typed in is done with (Return, Tab, a press elsewhere):
 * its text is the view's to take. */
static void take_the_field(void) {
    uint32_t i = s.editing;
    if (i < s.rows) {
        s.editing = NO_ROW;
        set(i);
    }
}

/* Tab: the field is taken, and the next field below it is typed in. */
static void on_to_the_next_field(void) {
    uint32_t next = s.editing + 1u;
    take_the_field();
    while (next < s.rows && s.row[next].kind != CONTROL_FIELD) {
        next++;
    }
    if (next < s.rows) {
        s.editing = next;
        draw();
    }
}

/* A key while a field is typed in: a printable one is added, Backspace
 * takes the last away, Return and Tab set the field, Escape leaves it as it
 * was. */
/* Page Up and Page Down move a long view's rows by three, as three turns of the wheel do: for a keyboard alone. */
static bool paged(uint32_t keysym) {
    if (keysym != KEY_PAGE_UP && keysym != KEY_PAGE_DOWN) {
        return false;
    }
    for (uint32_t i = 0; i < 3u; i++) {
        wheel_the_rows(keysym == KEY_PAGE_UP ? WHEEL_UP : WHEEL_DOWN);
    }
    return true;
}

static void on_key(uint32_t keysym) {
    struct control *c = s.editing < s.rows ? &s.row[s.editing] : NULL;
    size_t len = c != NULL ? strlen(c->value) : 0;
    if (paged(keysym) || c == NULL) {
        return;
    }
    if (keysym == KEY_RETURN) {
        take_the_field();
    } else if (keysym == KEY_TAB) {
        on_to_the_next_field();
    } else if (keysym == KEY_ESCAPE) {
        stop_editing();
    } else if (keysym == KEY_BACKSPACE && len > 0) {
        c->value[len - 1u] = '\0';
        draw();
    } else if (keysym >= 0x20u && keysym <= 0x7eu && len + 1u < sizeof c->value) {
        c->value[len] = (char)keysym, c->value[len + 1u] = '\0';
        draw();
    }
}

/* The slider being dragged follows the pointer, and is set when let go. */
/* A live slider's view is told of every step (a volume is heard moving),
 * and whether the drag goes on; the rows are not made anew, but a slider
 * that says its value has it said for where it is now. */
static void act_while_dragging(uint32_t i, bool down) {
    const struct pane *p = shown();
    s.row[i].dragging = down;
    if (s.row[i].live && p->act != NULL) {
        p->act(&s.row[i]);
    }
    if (s.row[i].beside && p->say != NULL) {
        p->say(&s.row[i]);
    }
}

static void drag_the_slider(int32_t x, bool down) {
    struct canvas_rect t = control_box(s.sliding);
    int32_t level = (x - t.x) * 100 / (t.w > 0 ? t.w : 1);
    uint32_t i = s.sliding;
    level = level < 0 ? 0 : (level > 100 ? 100 : level);
    if (level != s.row[i].level) { /* also when let go: a click with no drag sets it there */
        s.row[i].level = level;
        act_while_dragging(i, down);
        draw();
    }
    if (!down) {
        s.sliding = NO_ROW;
        s.row[i].dragging = false;
        set(i);
    }
}

/* A press in the list of views: that view is shown. */
static void choose_view(int32_t y) {
    uint32_t count = 0;
    int32_t at = y >= SIDE_TOP ? (y - SIDE_TOP) / SIDE_ROW : -1;
    (void)panes(&count);
    if (at >= 0 && at < (int32_t)count) {
        s.chosen = (uint32_t)at, s.open = NO_ROW, s.sliding = NO_ROW, s.editing = NO_ROW, s.list_first = 0, s.first = 0;
        fill();
        draw();
    }
}

static void on_pointer(const struct window_event *ev) {
    bool down = (ev->buttons & 1u) != 0, pressed = down && (s.buttons & 1u) == 0;
    s.buttons = ev->buttons;
    if ((ev->buttons & (WHEEL_UP | WHEEL_DOWN)) != 0) {
        wheel(ev->buttons, ev->x, ev->y);
        return;
    }
    if (pressed) {
        take_the_field(); /* a press anywhere ends typing; one on a field starts it there below */
    }
    if (s.sliding < s.rows) {
        drag_the_slider(ev->x, down);
    } else if (pressed && s.open < s.rows) {
        press_in_list(ev->x, ev->y);
    } else if (pressed && ev->x < SIDE_W) {
        choose_view(ev->y);
    } else if (pressed) {
        press_on_rows(ev->x, ev->y);
    }
}

/* The desktop asks for a window of that size: taken when it can hold the
 * list and a view, and everything is drawn again. */
static void take_size(int32_t width, int32_t height) {
    if (width >= SIDE_W + 360 && height >= UI_CONTENT_TOP + 320 && ui_window_resize(&s.ui, &s.win, width, height) == 0) {
        draw();
    }
}

/* A game controller changed: kept for its view, which is drawn again at
 * once when it is the one shown (a pad that came or went changes the rows). */
static void on_pad(const struct window_event *ev) {
    struct pad p;
    uint32_t n = pads_event_pad(ev, &p);
    if (n < PADS_MAX) {
        snprintf(p.name, sizeof p.name, "Controller %u", n + 1u);
    }
    panes_pad(n, &p);
    if (strcmp(shown()->name, PANE_CONTROLLERS) == 0 && s.sliding >= s.rows && s.open >= s.rows) {
        fill();
        draw();
    }
}

static void run(void) {
    struct window_event ev;
    for (;;) {
        int got = ui_next_event(&s.ui, &ev, REFRESH_MS);
        if (got < 0 || (got == 1 && ev.kind == EV_CLOSE)) {
            return;
        }
        if (got == 1 && ev.kind == EV_POINTER) {
            on_pointer(&ev);
        } else if (got == 1 && ev.kind == EV_LOOK) {
            draw(); /* light or dark changed */
        } else if (got == 1 && ev.kind == EV_CONFIGURE) {
            take_size(ev.x, ev.y);
        } else if (got == 1 && ev.kind == EV_KEY && ev.down != 0) {
            on_key(ev.keysym);
        } else if (got == 1 && ev.kind == EV_PAD) {
            on_pad(&ev);
        } else if (got == 0 && s.sliding >= s.rows && s.open >= s.rows && s.editing >= s.rows) {
            fill(); /* the facts move: uptime, traffic, what is mounted */
            draw();
        }
    }
}

/* The view whose name is `name`, capitals or not ("desktop": the wallpaper
 * and the look), chosen in the list; the first one stays for no such name. */
static void choose_the_pane_named(const char *name) {
    uint32_t count = 0;
    const struct pane *p = panes(&count);
    for (uint32_t i = 0; i < count; i++) {
        if (strcasecmp(p[i].name, name) == 0) {
            s.chosen = i;
        }
    }
}

/* `rio-settings mixer` is the small window of volumes alone; `rio-settings
 * <view>` opens the settings on that view (the desktop's Properties);
 * `rio-settings wi-fi <network>` on the Wi-Fi view with that network chosen. */
int main(int argc, char **argv) {
    bool mixer = argc > 1 && strcmp(argv[1], "mixer") == 0;
    (void)signal(SIGCHLD, SIG_DFL); /* whoever started us may ignore it; the views wait for the tools they run */
    s.only = mixer ? pane_mixer() : NULL;
    choose_the_pane_named(argc > 1 && !mixer ? argv[1] : "");
    if (argc > 2 && strcasecmp(argv[1], "wi-fi") == 0) {
        panes_wifi_choose(argv[2]);
    }
    if (!load_font("/usr/share/fonts/inter/Inter-Medium.ttf") ||
        !canvas_font_is(&s.font, "/usr/share/fonts/inter/Inter-Medium.ttf")) {
        fprintf(stderr, "rio-settings: no font\n");
        return 1;
    }
    if (ui_connect(&s.ui) != 0 || ui_window_open(&s.ui, &s.win, mixer ? MIXER_WIDTH : START_WIDTH, mixer ? MIXER_HEIGHT : START_HEIGHT,
                                                 mixer ? "Volume" : "System Settings") != 0) {
        fprintf(stderr, "rio-settings: %s\n", strerror(errno));
        return 1;
    }
    ui_window_resizable(&s.ui, &s.win);
    s.open = s.sliding = s.editing = NO_ROW;
    fill();
    draw();
    run();
    ui_window_close(&s.ui, &s.win);
    ui_disconnect(&s.ui);
    return 0;
}
