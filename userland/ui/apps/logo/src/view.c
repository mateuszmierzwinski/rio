#include "view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"
#include "keys.h"
#include "layout.h"
#include "look.h"
#include "menus.h"
#include "quokka.h"
#include "shapes.h"
#include "ui.h"
#include "view_parts.h"
#include "wrap.h"

#define LOG_ROWS_A_LINE 4u
#define LOG_ROW 17 /* pixels from one line of the log to the next */

bool view_begin(struct view *v, const struct canvas_font *font, const struct canvas_font *mono, struct ui_menu *menu) {
    struct canvas_rect place = layout_portrait();
    *v = (struct view){.font = font, .mono = mono != NULL ? mono : font, .menu = menu, .portrait_face = -1};
    v->portrait = (struct canvas){malloc((size_t)place.w * (size_t)place.h * 4u), place.w, place.h, place.w};
    return v->portrait.px != NULL;
}

void view_end(struct view *v) {
    free(v->portrait.px);
    v->portrait.px = NULL;
}

/* ── small things many parts use ─────────────────────────────────────── */

void view_button(const struct view *v, struct canvas *c, struct canvas_rect box, const char *words, enum view_button_look look) {
    static const canvas_color plates[] = {[BUTTON_PLAIN] = VIEW_WHITE, [BUTTON_CHOSEN] = VIEW_ACCENT, [BUTTON_DIM] = VIEW_PALE,
                                          [BUTTON_GO] = VIEW_GO, [BUTTON_HALT] = VIEW_HALT};
    canvas_color ink = look == BUTTON_PLAIN ? VIEW_INK : look == BUTTON_DIM ? VIEW_SOFT : VIEW_WHITE;
    int32_t width = canvas_text_width(v->font, 13.0f, words);
    if (box.w <= 0 || words[0] == '\0') {
        return;
    }
    canvas_round_rect(c, box, 8, 0xffcfc6b8u);
    canvas_round_rect(c, (struct canvas_rect){box.x + 1, box.y + 1, box.w - 2, box.h - 2}, 7, plates[look]);
    (void)canvas_text(c, v->font, box.x + (box.w - width) / 2, box.y + box.h / 2 + 5, 13.0f, words, ink);
}

uint32_t view_wrapped(const struct view *v, struct canvas *c, struct canvas_rect box, const char *words, canvas_color color) {
    struct wrap_line line[32];
    uint32_t rows = (uint32_t)(box.h / LAYOUT_BUBBLE_ROW);
    uint32_t count = wrap_text(v->font, VIEW_WORDS_PX, words, box.w, line, rows < 32u ? rows : 32u);
    char piece[256];
    for (uint32_t i = 0; i < count; i++) {
        uint32_t n = line[i].n < sizeof piece - 1u ? line[i].n : (uint32_t)sizeof piece - 1u;
        memcpy(piece, words + line[i].at, n);
        piece[n] = '\0';
        (void)canvas_text(c, v->font, box.x, box.y + 14 + (int32_t)i * LAYOUT_BUBBLE_ROW, VIEW_WORDS_PX, piece, color);
    }
    return count;
}

void view_stars(struct canvas *c, int32_t x, int32_t y, uint32_t earned) {
    for (uint32_t i = 0; i < PROGRESS_STARS; i++) {
        shape_star(c, (float)(x + 10 + (int32_t)i * 22), (float)(y + 10), 10.0f, i < earned ? VIEW_GOLD : VIEW_PALE);
    }
}

/* Words of a program at a place, every character LAYOUT_EDITOR_PITCH wide. */
static void code(const struct view *v, struct canvas *c, int32_t x, int32_t y, const char *words, canvas_color color) {
    (void)canvas_text_pitched(c, v->mono, x, y, VIEW_CODE_PX, LAYOUT_EDITOR_PITCH, words, color);
}

/* A caret between two characters. */
static void caret(struct canvas *c, int32_t x, int32_t y) {
    canvas_fill(c, (struct canvas_rect){x, y, 2, 16}, VIEW_ACCENT);
}

/* ── the field ───────────────────────────────────────────────────────── */

/* The stale part of the frame made again: the picture, the line the turtle is walking, the turtle. */
static void compose_frame(struct app *a, struct canvas_rect part) {
    struct turtle_segment walked;
    canvas_copy(&a->frame, part.x, part.y, &a->field.picture, part);
    if (a->walking && a->turtle.segments > a->field.drawn) {
        walked = a->turtle.segment[a->field.drawn];
        walked.x1 = (float)a->from.x, walked.y1 = (float)a->from.y;
        walked.x2 = (float)a->shown.x, walked.y2 = (float)a->shown.y;
        fieldview_draw_line(&a->field, &a->frame, &walked);
    }
    fieldview_draw_turtle(&a->field, &a->frame, &a->shown);
}

/* Where the turtle is, in words, right of the speed buttons. */
static struct canvas_rect draw_coordinates(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect next = layout_box(PART_NEXT_STEP, 0), field = layout_box(PART_FIELD, 0);
    struct canvas_rect box = {next.x + next.w + 8, next.y, field.x + field.w - next.x - next.w - 8, next.h};
    char words[64];
    canvas_fill(window, box, UI_PAPER);
    if (a->coordinates) {
        snprintf(words, sizeof words, "x %.0f  y %.0f  %.0f\u00b0", a->shown.x, a->shown.y, a->shown.heading);
        (void)canvas_text(window, v->font, box.x, box.y + 19, 12.5f, words, look_ink());
    }
    return box;
}

struct canvas_rect view_draw_field(struct view *v, struct app *a, struct canvas *window) {
    struct canvas_rect field = layout_box(PART_FIELD, 0), part = canvas_clip(&a->frame, a->field_stale), changed;
    a->field_stale = (struct canvas_rect){0, 0, 0, 0};
    if (part.w <= 0 || part.h <= 0) {
        return part;
    }
    compose_frame(a, part);
    canvas_copy(window, field.x + part.x, field.y + part.y, &a->frame, part);
    changed = (struct canvas_rect){field.x + part.x, field.y + part.y, part.w, part.h};
    return a->coordinates ? fieldview_union(changed, draw_coordinates(v, a, window)) : changed;
}

/* The whole field, in a thin frame. */
static void draw_field(struct view *v, struct app *a, struct canvas *window) {
    struct canvas_rect box = layout_box(PART_FIELD, 0);
    canvas_round_rect(window, (struct canvas_rect){box.x - 2, box.y - 2, box.w + 4, box.h + 4}, 4, 0xffb9c2ccu);
    a->field_stale = (struct canvas_rect){0, 0, a->frame.width, a->frame.height};
    (void)view_draw_field(v, a, window);
    (void)draw_coordinates(v, a, window);
}

/* ── under the field ─────────────────────────────────────────────────── */

static void draw_controls(const struct view *v, const struct app *a, struct canvas *window) {
    static const char *const speeds[LAYOUT_SPEEDS] = {"Step", "Slow", "Fast", "At once"};
    struct canvas_rect first = layout_box(PART_SPEED, 0);
    view_button(v, window, layout_box(PART_CLEAR, 0), "Clear", BUTTON_PLAIN);
    (void)canvas_text(window, v->font, first.x - 50, first.y + 19, 13.0f, "Speed", look_ink());
    for (uint32_t i = 0; i < LAYOUT_SPEEDS; i++) {
        view_button(v, window, layout_box(PART_SPEED, i), speeds[i], (uint32_t)a->speed == i ? BUTTON_CHOSEN : BUTTON_PLAIN);
    }
    view_button(v, window, layout_box(PART_NEXT_STEP, 0), "Next step", a->holding ? BUTTON_GO : BUTTON_DIM);
}

/* The command line: a prompt, the words typed (their end, when they are longer than the box), the caret. */
static void draw_cmdline(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect box = layout_box(PART_CMDLINE, 0);
    uint32_t fits = (uint32_t)((box.w - 40) / LAYOUT_EDITOR_PITCH), first = 0, column = 0;
    for (uint32_t i = 0; i < a->line.caret; i++) {
        column += ((uint8_t)a->line.text[i] & 0xc0u) != 0x80u ? 1u : 0u;
    }
    for (; column > fits; column--) {
        first += keys_utf8_length(a->line.text[first]);
    }
    canvas_round_rect(window, box, 6, a->focus == FOCUS_LINE ? VIEW_ACCENT : 0xffb9c2ccu);
    canvas_round_rect(window, (struct canvas_rect){box.x + 2, box.y + 2, box.w - 4, box.h - 4}, 5, VIEW_WHITE);
    code(v, window, box.x + 8, box.y + 19, ">", VIEW_ACCENT);
    code(v, window, box.x + 26, box.y + 19, a->line.text + first, VIEW_INK);
    if (a->focus == FOCUS_LINE) {
        caret(window, box.x + 26 + (int32_t)column * LAYOUT_EDITOR_PITCH, box.y + 6);
    }
}

/* One log line's rows drawn upwards from row `*row`; the row above them left in `*row`. */
static void draw_log_line(const struct view *v, struct canvas *window, const struct logbook_line *line, int32_t *row) {
    static const canvas_color inks[] = {[LOGBOOK_RAN] = VIEW_SOFT, [LOGBOOK_PRINTED] = VIEW_INK, [LOGBOOK_ERROR] = VIEW_HALT,
                                        [LOGBOOK_NOTE] = 0xff157a73u};
    struct canvas_rect box = layout_box(PART_LOG, 0);
    struct wrap_line part[LOG_ROWS_A_LINE];
    uint32_t parts = wrap_text(v->font, 13.0f, line->text, box.w - 20, part, LOG_ROWS_A_LINE);
    char piece[LOGBOOK_BYTES];
    for (uint32_t i = parts; i-- > 0 && *row >= 0; (*row)--) {
        memcpy(piece, line->text + part[i].at, part[i].n);
        piece[part[i].n] = '\0';
        (void)canvas_text(window, v->font, box.x + 10, box.y + 15 + *row * LOG_ROW, 13.0f, piece, inks[line->kind & 3u]);
    }
}

/* The log: the newest lines at the bottom, as many as fit. */
static void draw_log(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect box = layout_box(PART_LOG, 0);
    int32_t row = (int32_t)LAYOUT_LOG_ROWS - 1;
    canvas_round_rect(window, box, 6, look_field(210));
    for (uint32_t back = 0; row >= 0; back++) {
        const struct logbook_line *line = logbook_recent(&a->log, back);
        if (line == NULL) {
            break;
        }
        draw_log_line(v, window, line, &row);
    }
}

/* ── the tutor ───────────────────────────────────────────────────────── */

/* Quill's portrait made again when the face changed, then copied into the window. */
static void draw_portrait(struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect place = layout_portrait(), all = {0, 0, v->portrait.width, v->portrait.height};
    if (v->portrait_face != (int)a->tutor.face) {
        canvas_fill(&v->portrait, all, VIEW_PAPER);
        quokka_draw(&v->portrait, (struct canvas_rect){2, 6, all.w - 4, all.h - 10}, a->tutor.face);
        v->portrait_face = (int)a->tutor.face;
    }
    canvas_copy(window, place.x, place.y, &v->portrait, all);
}

/* The lesson's number and name, and the stars it has earned. */
static void draw_title(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect box = layout_title();
    const struct lesson *lesson = tutor_lesson(&a->tutor);
    char words[96];
    if (lesson == NULL) {
        snprintf(words, sizeof words, "Free play");
    } else {
        snprintf(words, sizeof words, "Lesson %u of %u: %s", (unsigned)a->tutor.lesson + 1u, (unsigned)lessons_count(a->style),
                 lesson->title);
        view_stars(window, box.x + box.w - 70, box.y + 2, a->progress.stars[a->tutor.lesson % LESSONS_MAX]);
    }
    (void)canvas_text(window, v->font, box.x, box.y + 18, 15.0f, words, VIEW_INK);
}

/* The speech bubble: a white plate with a tail toward Quill, and what Quill says in it. */
static void draw_bubble(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect box = layout_bubble();
    const float tail[6] = {(float)box.x + 2.0f, (float)box.y + 44.0f, (float)box.x - 12.0f, (float)box.y + 56.0f,
                           (float)box.x + 2.0f, (float)box.y + 66.0f};
    char words[TUTOR_WORDS];
    tutor_words(&a->tutor, words);
    canvas_round_rect(window, box, 14, VIEW_WHITE);
    canvas_triangle(window, tail, VIEW_WHITE);
    (void)view_wrapped(v, window, (struct canvas_rect){box.x + 12, box.y + 8, box.w - 22, box.h - 12}, words, VIEW_INK);
}

static void draw_tutor(struct view *v, const struct app *a, struct canvas *window) {
    canvas_round_rect(window, layout_tutor(), 10, VIEW_PAPER);
    draw_title(v, a, window);
    draw_portrait(v, a, window);
    draw_bubble(v, a, window);
    for (uint32_t slot = 0; slot < LAYOUT_TUTOR_BUTTONS; slot++) {
        enum tutor_button button = tutor_button_in(&a->tutor, slot);
        bool chosen = (button == TUTOR_OTHER_STYLE && a->tutor.other_style) || button == TUTOR_CHECK || button == TUTOR_NEXT_LESSON;
        view_button(v, window, layout_box(PART_TUTOR_BUTTON, slot), tutor_label(button), chosen ? BUTTON_CHOSEN : BUTTON_PLAIN);
    }
}

/* ── the editor ──────────────────────────────────────────────────────── */

/* The line over the editor: its name, the style switch, Run and Stop. */
static void draw_editor_head(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect run = layout_box(PART_RUN, 0), classic = layout_box(PART_STYLE, 0);
    (void)canvas_text(window, v->font, layout_box(PART_EDITOR, 0).x + 4, classic.y + 19, 14.0f, "Program", look_ink());
    view_button(v, window, classic, "Classic Logo", a->style == STYLE_CLASSIC ? BUTTON_CHOSEN : BUTTON_PLAIN);
    view_button(v, window, layout_box(PART_STYLE, 1), "C-like", a->style == STYLE_C ? BUTTON_CHOSEN : BUTTON_PLAIN);
    view_button(v, window, run, "Run", a->running ? BUTTON_DIM : BUTTON_GO);
    view_button(v, window, layout_box(PART_STOP, 0), "Stop", a->running ? BUTTON_HALT : BUTTON_DIM);
}

/* How many of a line's `bytes` make its first `fits` characters: what of a long line the editor shows. */
static uint32_t shown_bytes(const char *line, uint32_t bytes, uint32_t fits) {
    uint32_t n = 0;
    while (fits > 0 && n + keys_utf8_length(line[n]) <= bytes) {
        n += keys_utf8_length(line[n]);
        fits--;
    }
    return n;
}

/* One line of the program in its row: its number in the margin, its words. */
static void draw_editor_row(const struct view *v, const struct app *a, struct canvas *window, uint32_t row) {
    struct canvas_rect box = layout_box(PART_EDITOR, 0);
    uint32_t bytes, at = textarea_line_at(&a->editor, a->editor.top + row, &bytes);
    uint32_t fits = (uint32_t)((box.w - LAYOUT_GUTTER - 12) / LAYOUT_EDITOR_PITCH);
    int32_t y = box.y + 6 + (int32_t)row * LAYOUT_ROW;
    char words[256], number[12];
    bytes = shown_bytes(a->editor.text + at, bytes < sizeof words - 1u ? bytes : (uint32_t)sizeof words - 1u, fits);
    memcpy(words, a->editor.text + at, bytes);
    words[bytes] = 0;
    snprintf(number, sizeof number, "%3u", (unsigned)(a->editor.top + row + 1u));
    code(v, window, box.x + 4, y + 13, number, VIEW_SOFT);
    code(v, window, box.x + LAYOUT_GUTTER + 4, y + 13, words, VIEW_INK);
}

static void draw_editor(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect box = layout_box(PART_EDITOR, 0);
    uint32_t column, line = textarea_caret_line(&a->editor, &column), lines = textarea_lines(&a->editor);
    canvas_round_rect(window, box, 6, a->focus == FOCUS_EDITOR ? VIEW_ACCENT : 0xffb9c2ccu);
    canvas_round_rect(window, (struct canvas_rect){box.x + 2, box.y + 2, box.w - 4, box.h - 4}, 5, VIEW_WHITE);
    canvas_fill(window, (struct canvas_rect){box.x + LAYOUT_GUTTER, box.y + 4, 1, box.h - 8}, VIEW_PALE);
    for (uint32_t row = 0; row < LAYOUT_EDITOR_ROWS && a->editor.top + row < lines; row++) {
        draw_editor_row(v, a, window, row);
    }
    if (a->focus == FOCUS_EDITOR && line >= a->editor.top && line < a->editor.top + LAYOUT_EDITOR_ROWS) {
        caret(window, box.x + LAYOUT_GUTTER + 4 + (int32_t)column * LAYOUT_EDITOR_PITCH,
              box.y + 6 + (int32_t)(line - a->editor.top) * LAYOUT_ROW);
    }
    if (a->editor.n == 0 && a->focus != FOCUS_EDITOR) {
        (void)canvas_text(window, v->font, box.x + LAYOUT_GUTTER + 8, box.y + 20, 13.0f,
                          "Write a longer program here, then press Run.", VIEW_SOFT);
    }
}

void view_draw(struct view *v, struct app *a, struct canvas *window) {
    canvas_fill(window, (struct canvas_rect){0, UI_CONTENT_TOP, window->width, window->height - UI_CONTENT_TOP}, UI_PAPER);
    draw_field(v, a, window);
    draw_controls(v, a, window);
    draw_cmdline(v, a, window);
    draw_log(v, a, window);
    draw_tutor(v, a, window);
    draw_editor_head(v, a, window);
    draw_editor(v, a, window);
    if (v->menu != NULL) {
        menus_mark(a);
        ui_menu_draw(v->menu, window);
    }
    view_draw_card(v, a, window);
    a->stale = false;
}
