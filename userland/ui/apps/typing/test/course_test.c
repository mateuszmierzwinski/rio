/* course: the table is whole, and over the WHOLE course no drill asks for a key that was not taught yet. */
#include "course.h"

#include <string.h>

#include "check.h"
#include "compose.h"
#include "fingers.h"

static void test_every_lesson_is_whole(void) {
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        const struct course_lesson *lesson = course_lesson(i);
        CHECK(lesson != NULL && lesson->unit[0] != '\0' && lesson->title[0] != '\0' && lesson->keys != NULL);
        CHECK(course_drills(lesson) >= 3 && course_drills(lesson) <= COURSE_DRILLS_MAX);
        for (uint32_t tip = 0; tip < COURSE_TIPS; tip++) {
            CHECK(lesson->tip[tip] != NULL && strlen(lesson->tip[tip]) >= 20 && strlen(lesson->tip[tip]) <= 96);
        }
    }
    CHECK(course_lesson(COURSE_LESSONS) == NULL);
}

/* The heart of it: every written drill of lesson N uses only the keys of lessons 1 to N. */
static void test_no_drill_asks_for_an_untaught_key(void) {
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        const struct course_lesson *lesson = course_lesson(i);
        struct keyset keys = course_keys(i);
        for (uint32_t d = 0; d < course_drills(lesson); d++) {
            const struct course_drill *drill = &lesson->drill[d];
            if (drill->kind == COURSE_WORDS) {
                CHECK(drill->text == NULL);
                continue;
            }
            if (!keyset_covers(&keys, drill->text)) {
                fprintf(stderr, "lesson %u drill %u asks for a key not taught: %s\n", i + 1u, d + 1u, drill->text);
            }
            CHECK(keyset_covers(&keys, drill->text));
            CHECK(strlen(drill->text) >= 20 && strlen(drill->text) <= 100);
        }
    }
}

/* The same for the drills made from the word list, over many seeds. */
static void test_no_composed_drill_asks_for_an_untaught_key(void) {
    char text[128];
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        for (uint32_t seed = 1; seed <= 40; seed++) {
            struct compose_request r = {course_keys(i), NULL, seed * 7919u + i, COURSE_WORDS_LENGTH};
            size_t length = compose_text(&r, text, sizeof text);
            CHECK(length >= 30 && length <= COURSE_WORDS_LENGTH && keyset_covers(&r.keys, text));
        }
    }
}

/* A lesson's own drills use each of the keys it adds: nothing is taught and then left out. */
static void test_new_keys_are_drilled_in_their_lesson(void) {
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        const struct course_lesson *lesson = course_lesson(i);
        struct keyset used = {{0, 0}};
        for (uint32_t d = 0; d < course_drills(lesson); d++) {
            keyset_add_text(&used, lesson->drill[d].text);
        }
        CHECK(keyset_covers(&used, lesson->keys));
    }
}

static void test_keys_grow_and_every_one_has_a_finger(void) {
    struct keyset all = course_keys(COURSE_LESSONS - 1u), first = course_keys(0), past = course_keys(999);
    struct fingering f;
    uint32_t before = 0;
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        struct keyset keys = course_keys(i);
        CHECK(keyset_count(&keys) >= before);
        before = keyset_count(&keys);
    }
    for (int ch = KEYSET_FIRST; ch <= KEYSET_LAST; ch++) {
        CHECK(!keyset_has(&all, (char)ch) || fingers_for((char)ch, &f));
    }
    CHECK(keyset_count(&first) == 3 && keyset_has(&first, ' ') && keyset_has(&first, 'f') && keyset_has(&first, 'j'));
    CHECK(keyset_count(&all) >= 80 && keyset_count(&past) == keyset_count(&all));
    for (char ch = 'a'; ch <= 'z'; ch++) {
        CHECK(keyset_has(&all, ch) && keyset_has(&all, (char)(ch - 'a' + 'A')));
    }
}

static void test_the_speed_asked_for_rises(void) {
    CHECK(course_wanted_wpm(0) == 8 && course_wanted_wpm(COURSE_LESSONS - 1u) == 21);
    for (uint32_t i = 1; i < COURSE_LESSONS; i++) {
        CHECK(course_wanted_wpm(i) >= course_wanted_wpm(i - 1u));
    }
    CHECK(course_wanted_wpm(5000) == course_wanted_wpm(COURSE_LESSONS - 1u));
    CHECK(strcmp(course_kind_name(COURSE_WORDS), "Words") == 0 && strcmp(course_kind_name(COURSE_END), "") == 0);
}

int main(void) {
    RUN(test_every_lesson_is_whole);
    RUN(test_no_drill_asks_for_an_untaught_key);
    RUN(test_no_composed_drill_asks_for_an_untaught_key);
    RUN(test_new_keys_are_drilled_in_their_lesson);
    RUN(test_keys_grow_and_every_one_has_a_finger);
    RUN(test_the_speed_asked_for_rises);
    return check_failures != 0;
}
