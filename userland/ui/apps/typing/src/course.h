/* course: the lessons, from the home row outwards on a US keyboard. Each
 * lesson names the keys it adds, explains them on one screen and gives its
 * drills: the new keys alone, made-up syllables, words (made from the word
 * list for the keys taught so far) and sentences. A drill never asks for a
 * key that was not taught yet; the test checks every one. Pure. */
#ifndef RIO_TYPING_COURSE_H
#define RIO_TYPING_COURSE_H

#include <stdint.h>

#include "keyset.h"

#define COURSE_LESSONS 28u
#define COURSE_DRILLS_MAX 5u
#define COURSE_TIPS 4u
#define COURSE_WORDS_LENGTH 60u /* a words drill's length, in characters */

enum course_drill_kind { COURSE_END, COURSE_KEYS, COURSE_SYLLABLES, COURSE_WORDS, COURSE_SENTENCE };

struct course_drill {
    enum course_drill_kind kind; /* COURSE_END: the lesson has no more */
    const char *text;            /* NULL for COURSE_WORDS: composed when the drill starts */
};

struct course_lesson {
    const char *unit;
    const char *title;
    const char *keys;            /* the keys this lesson adds; "" for a review */
    const char *tip[COURSE_TIPS];
    struct course_drill drill[COURSE_DRILLS_MAX];
};

/* Lesson `index` (from 0); NULL past the last. */
const struct course_lesson *course_lesson(uint32_t index);

/* How many drills a lesson has. */
uint32_t course_drills(const struct course_lesson *lesson);

/* A drill kind's word for the screen: "New keys", "Syllables", "Words", "Sentences". */
const char *course_kind_name(enum course_drill_kind kind);

/* The keys taught by the lessons up to and with `index`, the space bar among them. */
struct keyset course_keys(uint32_t index);

/* The speed a lesson asks for to pass, in words a minute: modest, and rising through the course. */
uint32_t course_wanted_wpm(uint32_t index);

#endif
