#include "view.h"

#include <stdio.h>
#include <string.h>

#include "effects.h"
#include "look.h"
#include "stats.h"

#define TEXT_PX 28.0f
#define LINE_ROOM 96u
#define KEYS_SPACED_MOST 8u /* a longer list of new keys is set without spaces between them */

/* What every drawing function needs, handed on as one. */
struct view {
    struct canvas *c;
    const struct art_fonts *fonts;
    const struct app *a;
    int64_t now_ms;
};

static void words(const struct view *v, int32_t x, int32_t y, float px, const char *text, canvas_color colour) {
    (void)canvas_text(v->c, v->fonts->ui, x, y, px, text, colour);
}

static void words_in(const struct view *v, struct canvas_rect box, int32_t down, float px, const char *text, canvas_color colour) {
    art_words(v->c, v->fonts->ui, box, down, px, text, colour);
}

static struct canvas_rect whole_width(int32_t y) {
    return (struct canvas_rect){0, y, LAYOUT_W, 0};
}

static void plate(const struct view *v, struct canvas_rect at, int32_t radius, uint8_t alpha) {
    canvas_round_rect(v->c, at, radius, look_field(alpha));
}

/* The screen's name at the top left, a lesser line beside or under it, and who is learning at the right. */
static void draw_the_head(const struct view *v, const char *title, const char *lesser) {
    char who[LINE_ROOM];
    int32_t after = canvas_text(v->c, v->fonts->ui, LAYOUT_PAD, 84, 24.0f, title, look_ink());
    words(v, after + 16, 84, 14.0f, lesser, look_grey());
    snprintf(who, sizeof who, "Learner: %s", app_learner(v->a)->name);
    words(v, LAYOUT_W - LAYOUT_PAD - canvas_text_width(v->fonts->ui, 14.0f, who), 84, 14.0f, who, look_grey());
}

/* The buttons of the screen, the marked one inside its line. */
static void draw_the_buttons(const struct view *v) {
    struct app_buttons buttons = app_buttons(v->a);
    for (uint32_t i = 0; i < buttons.count; i++) {
        art_button(v->c, v->fonts->ui, layout_button(i, buttons.count, buttons.y), buttons.label[i], i == buttons.marked);
    }
}

/* Three stars in a row around (cx, cy): `earned` of them gold, the rest faint. */
static void draw_stars(const struct view *v, int32_t cx, int32_t cy, int32_t radius, uint32_t earned) {
    for (int32_t i = 0; i < (int32_t)STATS_STARS_MOST; i++) {
        canvas_color colour = (uint32_t)i < earned ? art_gold() : look_dark() ? canvas_rgba(86, 92, 110, 255) : canvas_rgba(214, 218, 228, 255);
        art_star(v->c, cx + (i - 1) * (radius * 2 + radius / 2), cy, radius, colour);
    }
}

/* What a lesson's card says under its title: the keys it adds (a space apart while they are few), or that it is a review. */
static void lesson_keys_line(const struct course_lesson *lesson, char *out, size_t room) {
    size_t length = 0;
    if (lesson->keys[0] == '\0') {
        snprintf(out, room, "review");
        return;
    }
    for (size_t i = 0; lesson->keys[i] != '\0' && length + 3u < room; i++) {
        out[length++] = lesson->keys[i];
        if (strlen(lesson->keys) <= KEYS_SPACED_MOST) {
            out[length++] = ' ';
        }
    }
    out[length] = '\0';
}

/* One lesson's card: its number, title and keys; its stars, or that it is still locked. */
static void draw_a_lesson_card(const struct view *v, uint32_t index) {
    const struct course_lesson *lesson = course_lesson(index);
    struct canvas_rect at = layout_lesson_card(index), disc = {at.x + 10, at.y + 17, 32, 32};
    bool open = progress_unlocked(app_learner(v->a), index), marked = index == v->a->lesson;
    char text[LINE_ROOM];
    if (marked) {
        canvas_round_rect(v->c, (struct canvas_rect){at.x - 2, at.y - 2, at.w + 4, at.h + 4}, 12, art_accent(255));
    }
    plate(v, at, 10, marked ? 255 : open ? 170 : 70);
    canvas_round_rect(v->c, disc, 16, open ? art_accent(255) : look_field(120));
    snprintf(text, sizeof text, "%u", index + 1u);
    words_in(v, disc, 21, 14.0f, text, open ? canvas_rgba(255, 255, 255, 255) : look_grey());
    words(v, at.x + 52, at.y + 28, 14.0f, lesson->title, open ? look_ink() : look_grey());
    lesson_keys_line(lesson, text, sizeof text);
    (void)canvas_text(v->c, v->fonts->mono, at.x + 52, at.y + 50, 13.0f, text, look_grey());
    if (open) {
        draw_stars(v, at.x + at.w - 38, at.y + 46, 7, app_learner(v->a)->stars[index]);
    } else {
        words(v, at.x + at.w - 52, at.y + 50, 11.0f, "locked", look_grey());
    }
}

static void draw_the_lessons(const struct view *v) {
    draw_the_head(v, "Lessons", course_lesson(v->a->lesson)->unit);
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        draw_a_lesson_card(v, i);
    }
}

/* The keyboard with a hand at each side, lit as the aid says. */
static void draw_the_aid(const struct view *v, const struct aid *aid, bool warn) {
    art_hand(v->c, layout_hand(true), true, aid);
    art_hand(v->c, layout_hand(false), false, aid);
    art_board(v->c, v->fonts, layout_board(), aid, warn);
}

/* A lesson explained: its unit and name, its four lines, what it asks for, and its keys lit on the keyboard. */
static void draw_the_explanation(const struct view *v) {
    const struct course_lesson *lesson = course_lesson(v->a->lesson);
    struct aid aid = aid_for_text(lesson->keys);
    char text[LINE_ROOM];
    snprintf(text, sizeof text, "Lesson %u: %s", v->a->lesson + 1u, lesson->title);
    draw_the_head(v, text, lesson->unit);
    for (int32_t i = 0; i < (int32_t)COURSE_TIPS; i++) {
        words(v, LAYOUT_PAD, 128 + i * 30, 17.0f, lesson->tip[i], look_ink());
    }
    snprintf(text, sizeof text, "To pass: %u%% accuracy at %u words a minute or more.", STATS_PASS_ACCURACY,
             course_wanted_wpm(v->a->lesson));
    words(v, LAYOUT_PAD, 262, 14.0f, text, look_grey());
    draw_the_aid(v, &aid, false);
    draw_the_buttons(v);
    words_in(v, whole_width(0), 622, 12.0f, "Return starts the drills. Escape goes back to the lessons.", look_grey());
}

/* One live figure on its plate: what it is, small, and its value. */
static void draw_a_figure(const struct view *v, uint32_t index, const char *label, const char *value) {
    struct canvas_rect at = layout_figure(index);
    plate(v, at, 8, 170);
    words(v, at.x + 10, at.y + 17, 11.0f, label, look_grey());
    words(v, at.x + 10, at.y + 38, 18.0f, value, look_ink());
}

static void draw_the_figures(const struct view *v) {
    const struct tally *t = &v->a->tally;
    int64_t typed = v->a->paused ? t->ms : drill_live_ms(&v->a->drill, t, v->now_ms);
    char value[LINE_ROOM];
    snprintf(value, sizeof value, "%u wpm", stats_wpm(t->hits, typed));
    draw_a_figure(v, 0, "Speed", value);
    snprintf(value, sizeof value, "%u%%", t->hits + t->misses != 0 ? stats_accuracy(t->hits, t->misses) : 100u);
    draw_a_figure(v, 1, "Accuracy", value);
    stats_clock(app_clock_ms(v->a, v->now_ms), value);
    draw_a_figure(v, 2, v->a->mode == APP_TEST ? "Time left" : "Time", value);
}

/* What is being typed, at the top left: the lesson and which of its drills, or the practice, or the test. */
static void draw_the_drill_head(const struct view *v) {
    const struct course_lesson *lesson = course_lesson(v->a->lesson);
    char title[LINE_ROOM], lesser[LINE_ROOM];
    if (v->a->mode == APP_LESSON) {
        snprintf(title, sizeof title, "Lesson %u: %s", v->a->lesson + 1u, lesson->title);
        snprintf(lesser, sizeof lesser, "Drill %u of %u: %s", v->a->part + 1u, course_drills(lesson),
                 course_kind_name(lesson->drill[v->a->part].kind));
    } else if (v->a->mode == APP_PRACTICE) {
        snprintf(title, sizeof title, "Free practice");
        snprintf(lesser, sizeof lesser, "%u characters to go", v->a->left + v->a->drill.length - v->a->drill.at);
    } else {
        snprintf(title, sizeof title, "Speed test");
        snprintf(lesser, sizeof lesser, "%s", v->a->limit_ms > 60000 ? "Three minutes" : "One minute");
    }
    words(v, LAYOUT_PAD, 80, 20.0f, title, look_ink());
    words(v, LAYOUT_PAD, 100, 13.0f, lesser, look_grey());
}

/* The colour of the text's character `index`: typed clean, typed after a slip, or still to come. */
static canvas_color colour_at(const struct view *v, uint32_t index) {
    const struct drill *d = &v->a->drill;
    if (index >= d->at) {
        return look_ink();
    }
    return d->slipped[index] != 0 ? art_bad(255) : art_good();
}

/* One line of the text, drawn in as few runs as it has colours. */
static void draw_a_text_line(const struct view *v, struct layout_line line, uint32_t row) {
    const struct drill *d = &v->a->drill;
    char run[LAYOUT_TEXT_COLUMNS + 1u];
    uint32_t from = 0;
    for (uint32_t col = 1; col <= line.length && line.length <= LAYOUT_TEXT_COLUMNS; col++) {
        canvas_color colour = colour_at(v, line.start + from);
        if (col < line.length && colour_at(v, line.start + col) == colour) {
            continue;
        }
        memcpy(run, d->text + line.start + from, col - from);
        run[col - from] = '\0';
        (void)canvas_text_pitched(v->c, v->fonts->mono, layout_text_cell(from, row).x + 1, layout_text_cell(from, row).y + 29,
                                  TEXT_PX, LAYOUT_TEXT_PITCH, run, colour);
        from = col;
    }
}

/* The mark under the character wanted next: the accent, or the wrong colour just after a wrong key. */
static void draw_the_cursor(const struct view *v, uint32_t first) {
    const struct drill *d = &v->a->drill;
    uint32_t in = layout_line_of(v->a->line, v->a->lines, d->at);
    struct canvas_rect cell;
    if (v->a->lines == 0 || drill_is_done(d) || in < first || in >= first + LAYOUT_TEXT_LINES) {
        return;
    }
    cell = layout_text_cell(d->at - v->a->line[in].start, in - first);
    canvas_round_rect(v->c, (struct canvas_rect){cell.x - 1, cell.y, cell.w + 2, cell.h}, 5,
                      app_flashes(v->a, v->now_ms) ? art_bad(150) : art_accent(90));
    canvas_fill_over(v->c, (struct canvas_rect){cell.x, cell.y + cell.h - 4, cell.w, 3},
                     app_flashes(v->a, v->now_ms) ? art_bad(255) : art_accent(255));
}

/* The text to type on its panel: the line being typed with the one before it and what comes next. */
static void draw_the_text(const struct view *v) {
    uint32_t current = layout_line_of(v->a->line, v->a->lines, v->a->drill.at);
    uint32_t first = layout_first_shown(v->a->lines, current, LAYOUT_TEXT_LINES);
    plate(v, layout_text_panel(), 12, 190);
    draw_the_cursor(v, first);
    for (uint32_t row = 0; row < LAYOUT_TEXT_LINES && first + row < v->a->lines; row++) {
        draw_a_text_line(v, v->a->line[first + row], row);
    }
}

/* Which finger the wanted key is for, in words under the keyboard. */
static void draw_the_finger_line(const struct view *v, char wanted) {
    struct fingering f;
    char text[LINE_ROOM];
    if (!fingers_for(wanted, &f)) {
        return;
    }
    if (wanted == ' ') {
        snprintf(text, sizeof text, "Space bar: a thumb");
    } else if (f.shift != SHIFT_NONE) {
        snprintf(text, sizeof text, "%c: %s, with the %s Shift", wanted, fingers_name(f.finger), f.shift == SHIFT_LEFT ? "left" : "right");
    } else {
        snprintf(text, sizeof text, "%c: %s", wanted, fingers_name(f.finger));
    }
    words_in(v, whole_width(0), 546, 15.0f, text, look_ink());
}

/* Under the text: the keyboard and hands with the wanted key lit, or a quiet line when they are hidden. */
static void draw_the_drill_aid(const struct view *v) {
    char wanted = drill_wanted(&v->a->drill);
    struct aid aid = aid_none();
    if (v->a->progress->aid_hidden) {
        words_in(v, whole_width(0), 400, 16.0f, "The keyboard and the hands are hidden. Your fingers know the way.", look_grey());
        return;
    }
    aid_add(&aid, wanted);
    draw_the_aid(v, &aid, app_flashes(v->a, v->now_ms));
    draw_the_finger_line(v, wanted);
}

static void draw_the_pause(const struct view *v) {
    struct canvas_rect at = {290, 150, 420, 130};
    canvas_round_rect(v->c, (struct canvas_rect){at.x - 2, at.y - 2, at.w + 4, at.h + 4}, 16, art_accent(255));
    canvas_round_rect(v->c, at, 14, look_dark() ? canvas_rgba(52, 58, 74, 255) : canvas_rgba(255, 255, 255, 255));
    words_in(v, at, 54, 26.0f, "Paused", look_ink());
    words_in(v, at, 92, 14.0f, "Return goes on. Escape leaves the drill.", look_grey());
}

static void draw_the_drill(const struct view *v) {
    draw_the_drill_head(v);
    draw_the_figures(v);
    draw_the_text(v);
    draw_the_drill_aid(v);
    words_in(v, whole_width(0), 622, 12.0f, "Eyes on the text. A wrong key does not move on: press the right one. Escape pauses.",
             look_grey());
    if (v->a->paused) {
        draw_the_pause(v);
    }
}

/* One figure of a result: large, with what it is under it. */
static void draw_a_result_figure(const struct view *v, int32_t column, const char *value, const char *label) {
    struct canvas_rect card = layout_card();
    struct canvas_rect box = {card.x + column * card.w / 3, card.y + 150, card.w / 3, 0};
    words_in(v, box, 34, 32.0f, value, look_ink());
    words_in(v, box, 58, 12.0f, label, look_grey());
}

/* The keys missed most, each on a chip of its finger's colour; or that none was missed. */
static void draw_the_missed_keys(const struct view *v, int32_t y) {
    struct canvas_rect card = layout_card();
    const char *missed = v->a->result.missed;
    int32_t count = (int32_t)strlen(missed), x = card.x + card.w / 2 + 8;
    if (count == 0) {
        words_in(v, (struct canvas_rect){card.x, y, card.w, 0}, 22, 15.0f, "No key missed: clean typing.", look_ink());
        return;
    }
    words(v, x - 16 - canvas_text_width(v->fonts->ui, 15.0f, "Keys missed most"), y + 22, 15.0f, "Keys missed most", look_grey());
    for (int32_t i = 0; i < count; i++) {
        struct fingering f = {0, FINGERS, SHIFT_NONE};
        char key[2] = {missed[i], '\0'};
        struct canvas_rect chip = {x + i * 42, y, 34, 34};
        (void)fingers_for(missed[i], &f);
        canvas_round_rect(v->c, chip, 8, art_finger(f.finger, 255));
        (void)canvas_text(v->c, v->fonts->mono, chip.x + 10, chip.y + 24, 20.0f, missed[i] == ' ' ? "_" : key,
                          canvas_rgba(255, 255, 255, 255));
    }
}

/* The result's heading and the line that says what it means. */
static void result_words(const struct view *v, const char **title, char *line, size_t room) {
    const struct app_result *r = &v->a->result;
    if (v->a->mode == APP_LESSON && r->passed) {
        *title = "Lesson passed";
        snprintf(line, room, "%s", v->a->lesson + 1u < COURSE_LESSONS ? "The next lesson is open." : "That was the last lesson. Well done!");
    } else if (v->a->mode == APP_LESSON) {
        *title = "Not yet";
        snprintf(line, room, "This lesson asks for %u%% accuracy at %u words a minute. Once more, calmly.", STATS_PASS_ACCURACY,
                 r->wanted_wpm);
    } else if (v->a->mode == APP_TEST) {
        *title = "Speed test done";
        snprintf(line, room, "Your best: %u words a minute%s", (unsigned)app_learner(v->a)->test_wpm[v->a->choice % PROGRESS_TESTS],
                 r->best ? ", and this was it!" : ".");
    } else {
        *title = "Practice done";
        snprintf(line, room, "The next practice leans towards the keys you missed.");
    }
}

static void draw_the_confetti(const struct view *v) {
    static const enum finger colour[CONFETTI_COLOURS] = {
        FINGER_LEFT_LITTLE, FINGER_LEFT_RING, FINGER_LEFT_MIDDLE, FINGER_LEFT_INDEX,
        FINGER_RIGHT_INDEX, FINGER_RIGHT_MIDDLE, FINGER_RIGHT_RING, FINGER_RIGHT_LITTLE};
    for (uint32_t i = 0; i < CONFETTI_PIECES && confetti_flies(&v->a->confetti); i++) {
        const struct confetti_piece *p = &v->a->confetti.piece[i];
        struct canvas_rect at = {p->x / 16, p->y / 16, p->size, p->size};
        if (at.y >= LAYOUT_TOP) {
            canvas_round_rect(v->c, at, 2, art_finger(colour[p->colour % CONFETTI_COLOURS], 255));
        }
    }
}

/* The card after a lesson, a practice or a test: speed, accuracy, time, the keys missed, the stars. */
static void draw_the_result(const struct view *v) {
    const struct app_result *r = &v->a->result;
    struct canvas_rect card = layout_card();
    const char *title = "";
    char text[LINE_ROOM];
    plate(v, card, 16, 220);
    result_words(v, &title, text, sizeof text);
    words_in(v, card, 52, 28.0f, title, look_ink());
    words_in(v, card, 330, 14.0f, text, look_grey());
    if (v->a->mode == APP_LESSON) {
        draw_stars(v, card.x + card.w / 2, card.y + 106, 24, r->stars);
    }
    snprintf(text, sizeof text, "%u", r->wpm);
    draw_a_result_figure(v, 0, text, "words a minute");
    snprintf(text, sizeof text, "%u%%", r->accuracy);
    draw_a_result_figure(v, 1, text, "accuracy");
    stats_clock(r->ms, text);
    draw_a_result_figure(v, 2, text, "time");
    draw_the_missed_keys(v, card.y + 244);
    draw_the_buttons(v);
    draw_the_confetti(v);
}

/* The choice of a practice's length or a test's time. */
static void draw_the_choice(const struct view *v) {
    struct canvas_rect card = layout_card();
    bool test = v->a->mode == APP_TEST;
    char text[LINE_ROOM];
    plate(v, card, 16, 220);
    words_in(v, card, 56, 28.0f, test ? "Speed test" : "Free practice", look_ink());
    words_in(v, card, 108, 15.0f, test ? "Type for one minute or for three. The clock starts with your first key."
                                       : "A text from all the keys you have learned,", look_ink());
    words_in(v, card, 132, 15.0f, test ? "Speed counts only what you typed right." : "leaning towards the keys you miss most.",
             look_ink());
    snprintf(text, sizeof text, "Keys up to lesson %u: %s", app_reached(v->a) + 1u, course_lesson(app_reached(v->a))->title);
    words_in(v, card, 180, 13.0f, text, look_grey());
    draw_the_buttons(v);
    words_in(v, card, 320, 12.0f, "Return starts the marked one. Escape goes back.", look_grey());
}

/* The name being written, in its field with a caret after it. */
static void draw_the_name_field(const struct view *v) {
    struct canvas_rect field = layout_name_field();
    int32_t after;
    canvas_round_rect(v->c, (struct canvas_rect){field.x - 2, field.y - 2, field.w + 4, field.h + 4}, 10, art_accent(255));
    canvas_round_rect(v->c, field, 8, look_dark() ? canvas_rgba(52, 58, 74, 255) : canvas_rgba(255, 255, 255, 255));
    after = canvas_text(v->c, v->fonts->ui, field.x + 14, field.y + 29, 20.0f, v->a->name, look_ink());
    canvas_fill_over(v->c, (struct canvas_rect){after + 2, field.y + 10, 2, 24}, art_accent(255));
}

/* Who is learning: a name to write, and the learners there are to pick from. */
static void draw_the_learners(const struct view *v) {
    const struct progress *p = v->a->progress;
    words_in(v, whole_width(0), 110, 26.0f, "Who is learning?", look_ink());
    draw_the_name_field(v);
    words_in(v, whole_width(0), 216, 13.0f, "Letters and digits, up to 16. Return takes the name. Escape goes back.", look_grey());
    words_in(v, whole_width(0), 242, 13.0f, p->learners > 1u ? "Or pick a learner:" : "", look_grey());
    for (uint32_t i = 0; i < p->learners; i++) {
        struct canvas_rect row = layout_learner_row(i);
        plate(v, row, 8, i == p->current ? 255 : 150);
        words(v, row.x + 14, row.y + 23, 15.0f, p->learner[i].name, look_ink());
    }
}

void view_draw(struct canvas *c, const struct art_fonts *fonts, const struct app *a, int64_t now_ms) {
    const struct view v = {c, fonts, a, now_ms};
    switch (a->screen) {
    case APP_LESSONS:
        draw_the_lessons(&v);
        break;
    case APP_EXPLAIN:
        draw_the_explanation(&v);
        break;
    case APP_DRILL:
        draw_the_drill(&v);
        break;
    case APP_RESULT:
        draw_the_result(&v);
        break;
    case APP_CHOICE:
        draw_the_choice(&v);
        break;
    default:
        draw_the_learners(&v);
        break;
    }
}
