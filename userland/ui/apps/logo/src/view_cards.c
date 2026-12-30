#include <stdio.h>
#include <string.h>

#include "effects.h"
#include "layout.h"
#include "view_parts.h"
#include "words.h"
#include "wrap.h"

#define HELP_ROW 19
#define HELP_EXAMPLE 64u
#define HELP_ROWS 23u /* in one of the two columns */

struct help_line {
    const char *example, *help;
};

/* What the C-like style writes its programs with, beside the turtle's functions. */
static const struct help_line c_forms[] = {
    {"for (int i = 0; i < 4; i++) { }", "a loop that counts"},
    {"while (x < 100) { }", "a loop that runs while it is true"},
    {"repeat (4) { }", "the short loop"},
    {"if (x > 3) { } else { }", "one or the other"},
    {"int n = 5;  float f = 2.5;", "a number with a name"},
    {"n = n + 1;  n += 2;  n++;", "change it"},
    {"void square(int size) { }", "a command of your own"},
    {"return n * 2;", "leave it, with a value"},
    {"break;  continue;", "leave a loop; skip a round"},
    {"== != < <= > >= && || !", "compare and combine"},
    {"// words for people", "a comment"},
};

/* One line of the help page: the word's line to type, and beside it what it does, cut to the room. */
static void draw_help_line(const struct view *v, struct canvas *c, struct canvas_rect at, const struct help_line *line) {
    struct wrap_line cut;
    char help[96];
    uint32_t n = wrap_text(v->font, 12.5f, line->help, at.w - 236, &cut, 1) > 0 ? cut.n : 0u;
    n = n < sizeof help - 1u ? n : (uint32_t)sizeof help - 1u;
    memcpy(help, line->help, n);
    help[n] = '\0';
    (void)canvas_text_pitched(c, v->mono, at.x, at.y + 13, 12.0f, 7, line->example, VIEW_INK);
    (void)canvas_text(c, v->font, at.x + 236, at.y + 13, 12.5f, help, VIEW_SOFT);
}

/* The help line of a word of the turtle's in a style; false for a word the style does not have. A classic
 * word's short form is shown after its example, written into `with_alias` (HELP_EXAMPLE bytes). */
static bool help_of(enum logo_style style, enum logo_word word, struct help_line *line, char *with_alias) {
    const struct logo_word_info *info = words_info(word);
    if (info == NULL || (style == STYLE_C ? info->c_name == NULL : info->name == NULL)) {
        return false;
    }
    *line = (struct help_line){style == STYLE_C ? info->c_example : info->example, info->help};
    if (style == STYLE_CLASSIC && info->alias != NULL) {
        snprintf(with_alias, HELP_EXAMPLE, "%s  (%s)", info->example, info->alias);
        line->example = with_alias;
    }
    return true;
}

/* Where the help page's line number `index` goes: down the first column, then the second. */
static struct canvas_rect help_place(struct canvas_rect card, uint32_t index) {
    return (struct canvas_rect){card.x + 24 + (int32_t)(index / HELP_ROWS) * 432, card.y + 60 + (int32_t)(index % HELP_ROWS) * HELP_ROW,
                                424, HELP_ROW};
}

static void draw_help(const struct view *v, const struct app *a, struct canvas *c) {
    struct canvas_rect card = layout_card(true);
    struct help_line line;
    char with_alias[HELP_EXAMPLE];
    uint32_t index = 0;
    (void)canvas_text(c, v->font, card.x + 24, card.y + 34, 18.0f,
                      a->style == STYLE_C ? "What the turtle understands: the C-like style" : "What the turtle understands: classic Logo",
                      VIEW_INK);
    for (uint32_t word = W_NONE + 1u; word < W_COUNT; word++) {
        if (help_of(a->style, (enum logo_word)word, &line, with_alias)) {
            draw_help_line(v, c, help_place(card, index++), &line);
        }
    }
    for (uint32_t i = 0; a->style == STYLE_C && i < sizeof c_forms / sizeof c_forms[0]; i++) {
        draw_help_line(v, c, help_place(card, index++), &c_forms[i]);
    }
    view_button(v, c, layout_card_part(true, PART_CARD_CLOSE, 0), "Close", BUTTON_PLAIN);
}

/* One lesson's row on the list: its number and name, its stars; the open lesson's row is marked. */
static void draw_lesson_row(const struct view *v, const struct app *a, struct canvas *c, uint32_t index) {
    struct canvas_rect row = layout_card_part(true, PART_CARD_LESSON, index);
    const struct lesson *lesson = lessons_get(a->style, index);
    bool open = a->tutor.stage != TUTOR_FREE && a->tutor.lesson == index;
    char words[96];
    snprintf(words, sizeof words, "%2u.  %s", (unsigned)index + 1u, lesson->title);
    canvas_round_rect(c, row, 8, open ? VIEW_ACCENT : VIEW_WHITE);
    (void)canvas_text(c, v->font, row.x + 12, row.y + 21, 14.0f, words, open ? VIEW_WHITE : VIEW_INK);
    view_stars(c, row.x + row.w - 78, row.y + 6, a->progress.stars[index % LESSONS_MAX]);
}

static void draw_lessons(const struct view *v, const struct app *a, struct canvas *c) {
    struct canvas_rect card = layout_card(true);
    char total[64];
    snprintf(total, sizeof total, "Stars: %u of %u", (unsigned)progress_total(&a->progress),
             (unsigned)(lessons_count(a->style) * PROGRESS_STARS));
    (void)canvas_text(c, v->font, card.x + 24, card.y + 36, 20.0f, "Lessons", VIEW_INK);
    (void)canvas_text(c, v->font, card.x + 130, card.y + 36, 14.0f, total, VIEW_SOFT);
    for (uint32_t i = 0; i < lessons_count(a->style); i++) {
        draw_lesson_row(v, a, c, i);
    }
    view_button(v, c, layout_card_part(true, PART_CARD_CLOSE, 0), "Close", BUTTON_PLAIN);
}

static void draw_question(const struct view *v, const struct app *a, struct canvas *c) {
    struct canvas_rect card = layout_card(false);
    (void)view_wrapped(v, c, (struct canvas_rect){card.x + 24, card.y + 24, card.w - 48, 80}, a->question, VIEW_INK);
    view_button(v, c, layout_card_part(false, PART_CARD_ANSWER, 0), "Yes", BUTTON_CHOSEN);
    view_button(v, c, layout_card_part(false, PART_CARD_ANSWER, 1), "No", BUTTON_PLAIN);
}

void view_draw_card(const struct view *v, const struct app *a, struct canvas *window) {
    struct canvas_rect card = layout_card(a->card != CARD_QUESTION);
    if (a->card == CARD_NONE) {
        return;
    }
    canvas_fill_over(window, (struct canvas_rect){0, LAYOUT_TOP, window->width, window->height - LAYOUT_TOP}, 0x66000000u);
    canvas_round_rect(window, (struct canvas_rect){card.x - 2, card.y - 2, card.w + 4, card.h + 4}, 16, 0xffcfc6b8u);
    canvas_round_rect(window, card, 14, VIEW_PAPER);
    if (a->card == CARD_HELP) {
        draw_help(v, a, window);
    } else if (a->card == CARD_LESSONS) {
        draw_lessons(v, a, window);
    } else {
        draw_question(v, a, window);
    }
}
