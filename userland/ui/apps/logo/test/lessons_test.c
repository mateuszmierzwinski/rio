/* lessons: no lesson can ship unsolvable. In both styles every lesson's
 * example runs, every task's model answer passes that task's own check, an
 * example never solves its task by itself, and everything the tutor says
 * fits where it is shown. */
#include "lessons.h"

#include <stdio.h>
#include <string.h>

#include "check.h"
#include "layout.h"
#include "ran.h"
#include "text.h"
#include "wrap.h"

static struct figure target;
static struct canvas_font font;
static bool has_font;

static void load_font(void) {
    static uint8_t ttf[2 << 20];
    FILE *file = fopen("third_party/fonts/inter/Inter-Medium.ttf", "rb");
    size_t n = file != NULL ? fread(ttf, 1, sizeof ttf, file) : 0;
    if (file != NULL) {
        fclose(file);
    }
    has_font = n > 0 && canvas_font_load(&font, ttf, n) == 0;
    CHECK(has_font);
}

/* The figure of a lesson's task, as the app makes it: from the model answer, or from the example where the task asks for one's own picture. */
static bool make_target(enum logo_style style, const struct lesson *lesson) {
    const struct lesson_code *code = &lesson->in[style];
    if (ran(style, lesson->spec.own ? code->example : code->model) != LOGO_FINE) {
        return false;
    }
    figure_from(&target, ran_turtle.segment, ran_turtle.segments);
    return true;
}

static enum check_verdict verdict_on(enum logo_style style, const struct lesson *lesson, const char *program) {
    if (ran(style, program) != LOGO_FINE) {
        fprintf(stderr, "  did not run: %s\n", program);
        return CHECK_VERDICTS;
    }
    return check_drawing(&lesson->spec, &target, ran_turtle.segment, ran_turtle.segments, &ran_program).verdict;
}

static void test_the_courses(void) {
    CHECK(lessons_count(STYLE_CLASSIC) == 20 && lessons_count(STYLE_C) == 21);
    CHECK(lessons_get(STYLE_CLASSIC, 20) == NULL && lessons_get(STYLE_C, 20) != NULL && lessons_get(STYLE_C, 21) == NULL);
    CHECK(lessons_get(STYLE_CLASSIC, 0) == lessons_get(STYLE_C, 0)); /* one story, two ways of writing it */
    CHECK(lessons_count(STYLE_C) <= LESSONS_MAX && lessons_count(STYLE_C) <= LAYOUT_CARD_LESSONS);
}

static void test_every_model_answer_passes_its_task(void) {
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < lessons_count((enum logo_style)style); i++) {
            const struct lesson *lesson = lessons_get((enum logo_style)style, i);
            fprintf(stderr, "  style %d lesson %u: %s\n", style, (unsigned)i + 1u, lesson->title);
            CHECK(make_target((enum logo_style)style, lesson));
            CHECK(verdict_on((enum logo_style)style, lesson, lesson->in[style].model) == CHECK_RIGHT);
        }
    }
}

static void test_every_example_runs_and_does_not_solve_the_task(void) {
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < lessons_count((enum logo_style)style); i++) {
            const struct lesson *lesson = lessons_get((enum logo_style)style, i);
            enum check_verdict verdict;
            CHECK(make_target((enum logo_style)style, lesson));
            verdict = verdict_on((enum logo_style)style, lesson, lesson->in[style].example);
            CHECK(verdict != CHECK_VERDICTS && verdict != CHECK_RIGHT);
            CHECK(ran_turtle.segments > 0); /* an example shows something */
        }
    }
}

static void test_the_two_styles_ask_for_the_same_picture(void) {
    static struct figure classic;
    for (uint32_t i = 0; i < lessons_count(STYLE_CLASSIC); i++) {
        const struct lesson *lesson = lessons_get(STYLE_CLASSIC, i);
        CHECK(make_target(STYLE_CLASSIC, lesson));
        classic = target;
        CHECK(verdict_on(STYLE_C, lesson, lesson->in[STYLE_C].model) == CHECK_RIGHT || lesson->spec.own);
        CHECK(make_target(STYLE_C, lesson));
        CHECK(target.lines == classic.lines);
    }
}

/* Whether a text fits the speech bubble with this much put before it. */
static bool fits_bubble(const char *before, const char *text) {
    static struct wrap_line line[64];
    struct canvas_rect bubble = layout_bubble();
    char whole[1200];
    snprintf(whole, sizeof whole, "%s%s", before, text);
    return wrap_text(has_font ? &font : NULL, 13.5f, whole, bubble.w - 22, line, 64) <= LAYOUT_BUBBLE_ROWS;
}

static void test_what_the_tutor_says_fits_the_bubble(void) {
    char task[700];
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < lessons_count((enum logo_style)style); i++) {
            const struct lesson *lesson = lessons_get((enum logo_style)style, i);
            const struct lesson_code *code = &lesson->in[style];
            snprintf(task, sizeof task, "Your task: %s\n\n", lesson->task);
            CHECK(code->say[0] != NULL && strlen(lesson->title) <= 28u);
            for (uint32_t k = 0; k < LESSON_SAYS && code->say[k] != NULL; k++) {
                CHECK(fits_bubble("", code->say[k]));
            }
            for (uint32_t k = 0; k < LESSON_HINTS; k++) {
                CHECK(code->hint[k] != NULL && fits_bubble(task, code->hint[k]));
                CHECK(strlen(code->hint[k]) + 10u < 320u); /* the tutor's room for an answer */
            }
            if (!fits_bubble("My example in the C-like style looks like this:\n", code->example)) {
                fprintf(stderr, "  style %d lesson %u: the example does not fit the bubble\n", style, (unsigned)i + 1u);
            }
            CHECK(fits_bubble("My example in the C-like style looks like this:\n", code->example));
        }
    }
}

static void test_what_is_said_to_a_verdict_fits_too(void) {
    char said[320], task[700];
    const struct lesson *longest = lessons_get(STYLE_C, 14);
    snprintf(task, sizeof task, "Your task: %s\n\n", longest->task);
    for (int verdict = 0; verdict < CHECK_VERDICTS; verdict++) {
        struct check_result r = {.verdict = (enum check_verdict)verdict, .have = 12, .want = 18};
        lessons_say_verdict(&r, lessons_get(STYLE_CLASSIC, 12), STYLE_CLASSIC, said, sizeof said);
        CHECK(strlen(said) > 10 && strstr(said, "%") == NULL && fits_bubble(task, said));
    }
    lessons_say_verdict(&(struct check_result){.verdict = CHECK_NEEDS_NAMED}, lessons_get(STYLE_CLASSIC, 12), STYLE_CLASSIC, said, sizeof said);
    CHECK(strstr(said, "named square") != NULL);
    lessons_say_verdict(&(struct check_result){.verdict = CHECK_TOO_FEW_LINES, .have = 3, .want = 4}, NULL, STYLE_C, said, sizeof said);
    CHECK(strstr(said, "3 lines") != NULL && strstr(said, "needs 4") != NULL);
    lessons_say_verdict(&(struct check_result){.verdict = CHECK_OPEN}, NULL, STYLE_C, said, 8);
    CHECK(strlen(said) == 7);
}

/* The longest line of a text, in characters. */
static size_t widest_line(const char *text) {
    size_t widest = 0;
    while (*text != '\0') {
        size_t n = strcspn(text, "\n");
        widest = n > widest ? n : widest;
        text += n + (text[n] == '\n' ? 1u : 0u);
    }
    return widest;
}

static void test_examples_fit_the_editor(void) {
    size_t fits = (size_t)((layout_box(PART_EDITOR, 0).w - LAYOUT_GUTTER - 12) / LAYOUT_EDITOR_PITCH);
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < lessons_count((enum logo_style)style); i++) {
            size_t widest = widest_line(lessons_get((enum logo_style)style, i)->in[style].example);
            if (widest > fits) {
                fprintf(stderr, "  style %d lesson %u: a line of %u characters\n", style, (unsigned)i + 1u, (unsigned)widest);
            }
            CHECK(widest <= fits);
        }
        for (uint32_t i = 0; i < GALLERY_COUNT; i++) {
            CHECK(widest_line(lessons_gallery(i)->program[style]) <= fits);
        }
    }
}

static void test_a_hint_is_never_the_whole_answer(void) {
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < lessons_count((enum logo_style)style); i++) {
            const struct lesson_code *code = &lessons_get((enum logo_style)style, i)->in[style];
            for (uint32_t k = 0; k < LESSON_HINTS; k++) {
                CHECK(strstr(code->hint[k], code->model) == NULL);
            }
        }
    }
}

static void test_the_gallery_runs(void) {
    CHECK(lessons_gallery(GALLERY_COUNT) == NULL);
    for (int style = 0; style < STYLES; style++) {
        for (uint32_t i = 0; i < GALLERY_COUNT; i++) {
            const struct gallery_piece *piece = lessons_gallery(i);
            CHECK(ran((enum logo_style)style, piece->program[style]) == LOGO_FINE && ran_turtle.segments >= 50);
            CHECK(strlen(piece->title) <= 16u);
        }
    }
}

int main(void) {
    load_font();
    RUN(test_the_courses);
    RUN(test_every_model_answer_passes_its_task);
    RUN(test_every_example_runs_and_does_not_solve_the_task);
    RUN(test_the_two_styles_ask_for_the_same_picture);
    RUN(test_what_the_tutor_says_fits_the_bubble);
    RUN(test_what_is_said_to_a_verdict_fits_too);
    RUN(test_examples_fit_the_editor);
    RUN(test_a_hint_is_never_the_whole_answer);
    RUN(test_the_gallery_runs);
    return check_failures != 0;
}
