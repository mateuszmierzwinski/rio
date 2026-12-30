/* tutor: the story bubble by bubble, the task, the hints, the verdicts, the stars. */
#include "tutor.h"

#include <string.h>

#include "check.h"

static struct tutor t;
static char words[TUTOR_WORDS];
static bool began;

static const char *said(void) {
    tutor_words(&t, words);
    return words;
}

static void test_a_lesson_is_told_then_set(void) {
    tutor_open(&t, STYLE_CLASSIC, 0);
    CHECK(t.stage == TUTOR_TELLING && t.face == FACE_EXPLAINING && strstr(said(), "Quill") != NULL);
    CHECK(tutor_button_in(&t, 0) == TUTOR_BACK && tutor_button_in(&t, 1) == TUTOR_NEXT && tutor_button_in(&t, 2) == TUTOR_EXAMPLE);
    CHECK(!tutor_press(&t, TUTOR_BACK, &began)); /* the first bubble: no way back */
    CHECK(tutor_press(&t, TUTOR_NEXT, &began) && !began && strstr(said(), "forward 50") != NULL);
    CHECK(tutor_press(&t, TUTOR_NEXT, &began) && !began && tutor_press(&t, TUTOR_NEXT, &began) && began);
    CHECK(t.stage == TUTOR_TASK && strncmp(said(), "Your task: Draw one straight line", 33) == 0);
    CHECK(tutor_button_in(&t, 1) == TUTOR_HINT && tutor_button_in(&t, 2) == TUTOR_CHECK);
    CHECK(!tutor_press(&t, TUTOR_NEXT, &began)); /* no further by Next: only by solving */
    CHECK(tutor_press(&t, TUTOR_BACK, &began) && t.stage == TUTOR_TELLING && t.said == 2);
}

static void test_the_story_is_told_in_the_styles_words(void) {
    tutor_open(&t, STYLE_C, 0);
    (void)tutor_press(&t, TUTOR_NEXT, &began);
    CHECK(strstr(said(), "move_turtle(50);") != NULL && strstr(said(), "forward 50") == NULL);
    CHECK(tutor_press(&t, TUTOR_OTHER_STYLE, &began) && strstr(said(), "classic Logo") != NULL && strstr(said(), "forward 50") != NULL);
    CHECK(tutor_press(&t, TUTOR_OTHER_STYLE, &began) && strstr(said(), "move_turtle(50);") != NULL);
    tutor_restyle(&t, STYLE_CLASSIC);
    CHECK(t.lesson == 0 && t.said == 1 && strstr(said(), "forward 50") != NULL);
}

static void test_hints_cost_stars(void) {
    struct check_result right = {.verdict = CHECK_RIGHT};
    tutor_open(&t, STYLE_CLASSIC, 4);
    CHECK(!tutor_press(&t, TUTOR_HINT, &began)); /* no hint before the task is set */
    (void)tutor_press(&t, TUTOR_NEXT, &began), (void)tutor_press(&t, TUTOR_NEXT, &began);
    CHECK(t.stage == TUTOR_TASK);
    CHECK(tutor_press(&t, TUTOR_HINT, &began) && strstr(said(), "Hint 1: ") != NULL && t.hints == 1);
    CHECK(tutor_press(&t, TUTOR_HINT, &began) && strstr(said(), "Hint 2: ") != NULL);
    CHECK(tutor_press(&t, TUTOR_HINT, &began) && strstr(said(), "Hint 3: ") != NULL);
    CHECK(tutor_press(&t, TUTOR_HINT, &began) && strstr(said(), "Hint 3: ") != NULL && t.hints == 3); /* the last one again */
    tutor_checked(&t, &right);
    CHECK(t.stage == TUTOR_SOLVED && t.stars == 1 && t.face == FACE_CHEERING && strstr(said(), "1 of 3 stars") != NULL);
    CHECK(tutor_stars_for(0) == 3 && tutor_stars_for(1) == 2 && tutor_stars_for(2) == 1 && tutor_stars_for(99) == 1);
}

static void test_a_wrong_answer_puzzles_and_helps(void) {
    struct check_result open = {.verdict = CHECK_OPEN}, right = {.verdict = CHECK_RIGHT};
    tutor_open(&t, STYLE_CLASSIC, 4);
    tutor_checked(&t, &open);
    CHECK(t.stage == TUTOR_TELLING && t.face == FACE_EXPLAINING); /* a check before the task is set is nothing */
    (void)tutor_press(&t, TUTOR_NEXT, &began), (void)tutor_press(&t, TUTOR_NEXT, &began);
    tutor_checked(&t, &open);
    CHECK(t.stage == TUTOR_TASK && t.face == FACE_PUZZLED && strstr(said(), "Almost! The last side does not meet the first.") != NULL);
    CHECK(strstr(said(), "Your task: Draw a square") != NULL); /* the task stays in sight */
    tutor_checked(&t, &right);
    CHECK(t.stage == TUTOR_SOLVED && t.stars == 3 && strstr(said(), "3 of 3 stars") != NULL && strstr(said(), "Next lesson") != NULL);
    CHECK(tutor_button_in(&t, 1) == TUTOR_NEXT_LESSON);
}

static void test_the_last_lesson_and_free_play(void) {
    struct check_result right = {.verdict = CHECK_RIGHT};
    tutor_open(&t, STYLE_CLASSIC, 19);
    (void)tutor_press(&t, TUTOR_NEXT, &began), (void)tutor_press(&t, TUTOR_NEXT, &began), (void)tutor_press(&t, TUTOR_NEXT, &began);
    tutor_checked(&t, &right);
    CHECK(strstr(said(), "the last lesson") != NULL);
    tutor_open(&t, STYLE_CLASSIC, 20);
    CHECK(t.stage == TUTOR_FREE && tutor_lesson(&t) == NULL && strstr(said(), "Free play") != NULL);
    CHECK(tutor_button_in(&t, 0) == TUTOR_GALLERY && tutor_button_in(&t, 4) == TUTOR_LESSONS);
    CHECK(strcmp(tutor_label(TUTOR_GALLERY + 1), "Snowflake") == 0 && strcmp(tutor_label(TUTOR_CHECK), "Check") == 0);
    CHECK(tutor_label(TUTOR_BUTTONS)[0] == '\0' && tutor_button_in(&t, TUTOR_SLOTS) == TUTOR_NO_BUTTON);
    CHECK(!tutor_press(&t, TUTOR_OTHER_STYLE, &began) && !tutor_press(&t, TUTOR_HINT, &began));
}

static void test_the_c_like_course_has_a_lesson_more(void) {
    tutor_open(&t, STYLE_C, 20);
    CHECK(t.stage == TUTOR_TELLING && strstr(said(), "for loop counts") != NULL);
    CHECK(tutor_press(&t, TUTOR_OTHER_STYLE, &began) && strstr(said(), "only in the C-like course") != NULL);
    tutor_restyle(&t, STYLE_CLASSIC);
    CHECK(t.stage == TUTOR_FREE); /* classic Logo has no such lesson */
}

int main(void) {
    RUN(test_a_lesson_is_told_then_set);
    RUN(test_the_story_is_told_in_the_styles_words);
    RUN(test_hints_cost_stars);
    RUN(test_a_wrong_answer_puzzles_and_helps);
    RUN(test_the_last_lesson_and_free_play);
    RUN(test_the_c_like_course_has_a_lesson_more);
    return check_failures != 0;
}
