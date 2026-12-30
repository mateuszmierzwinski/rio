#include "tutor.h"

#include <stdio.h>
#include <string.h>

const struct lesson *tutor_lesson(const struct tutor *t) {
    return t->stage == TUTOR_FREE ? NULL : lessons_get(t->style, t->lesson);
}

void tutor_play(struct tutor *t, enum logo_style style) {
    *t = (struct tutor){.style = style, .stage = TUTOR_FREE, .face = FACE_EXPLAINING};
}

void tutor_open(struct tutor *t, enum logo_style style, uint32_t lesson) {
    if (lesson >= lessons_count(style)) {
        tutor_play(t, style);
        return;
    }
    *t = (struct tutor){.style = style, .lesson = lesson, .stage = TUTOR_TELLING, .face = FACE_EXPLAINING};
}

void tutor_restyle(struct tutor *t, enum logo_style style) {
    t->style = style;
    t->other_style = false;
    if (t->stage != TUTOR_FREE && t->lesson >= lessons_count(style)) {
        tutor_play(t, style);
    }
}

enum tutor_button tutor_button_in(const struct tutor *t, uint32_t slot) {
    static const uint8_t slots[4][TUTOR_SLOTS] = {
        [TUTOR_TELLING] = {TUTOR_BACK, TUTOR_NEXT, TUTOR_EXAMPLE, TUTOR_OTHER_STYLE, TUTOR_NO_BUTTON},
        [TUTOR_TASK] = {TUTOR_BACK, TUTOR_HINT, TUTOR_CHECK, TUTOR_EXAMPLE, TUTOR_OTHER_STYLE},
        [TUTOR_SOLVED] = {TUTOR_BACK, TUTOR_NEXT_LESSON, TUTOR_LESSONS, TUTOR_NO_BUTTON, TUTOR_NO_BUTTON},
        [TUTOR_FREE] = {TUTOR_GALLERY, TUTOR_GALLERY + 1, TUTOR_GALLERY + 2, TUTOR_GALLERY + 3, TUTOR_LESSONS},
    };
    return slot < TUTOR_SLOTS && t->stage <= TUTOR_FREE ? (enum tutor_button)slots[t->stage][slot] : TUTOR_NO_BUTTON;
}

const char *tutor_label(enum tutor_button button) {
    static const char *const labels[TUTOR_GALLERY] = {
        [TUTOR_NO_BUTTON] = "", [TUTOR_BACK] = "Back", [TUTOR_NEXT] = "Next", [TUTOR_EXAMPLE] = "Run example",
        [TUTOR_OTHER_STYLE] = "Other style", [TUTOR_HINT] = "Hint", [TUTOR_CHECK] = "Check",
        [TUTOR_NEXT_LESSON] = "Next lesson", [TUTOR_LESSONS] = "Lessons",
    };
    if (button >= TUTOR_GALLERY && button < TUTOR_BUTTONS) {
        return lessons_gallery((uint32_t)button - TUTOR_GALLERY)->title;
    }
    return button < TUTOR_GALLERY ? labels[button] : "";
}

/* How many bubbles the lesson's story has in the tutor's style. */
static uint32_t says(const struct tutor *t) {
    const struct lesson *lesson = tutor_lesson(t);
    uint32_t count = 0;
    while (lesson != NULL && count < LESSON_SAYS && lesson->in[t->style].say[count] != NULL) {
        count++;
    }
    return count;
}

/* Back: from the task or its solution to the story's last bubble, else a bubble back. */
static bool go_back(struct tutor *t) {
    if (t->stage == TUTOR_TASK || t->stage == TUTOR_SOLVED) {
        t->stage = TUTOR_TELLING;
        t->said = says(t) > 0 ? says(t) - 1u : 0u;
    } else if (t->stage == TUTOR_TELLING && t->said > 0) {
        t->said--;
    } else {
        return false;
    }
    t->face = FACE_EXPLAINING;
    t->answer[0] = '\0';
    return true;
}

/* Next: the next bubble, and after the last one the task. */
static bool go_on(struct tutor *t, bool *began_task) {
    if (t->stage != TUTOR_TELLING) {
        return false;
    }
    if (t->said + 1u < says(t)) {
        t->said++;
    } else {
        t->stage = TUTOR_TASK;
        t->answer[0] = '\0';
        *began_task = true;
    }
    return true;
}

/* The next hint, the last one again once all were given. */
static bool give_hint(struct tutor *t) {
    const struct lesson *lesson = tutor_lesson(t);
    uint32_t which = t->hints < LESSON_HINTS ? t->hints : LESSON_HINTS - 1u;
    if (t->stage != TUTOR_TASK || lesson == NULL) {
        return false;
    }
    snprintf(t->answer, sizeof t->answer, "Hint %u: %s", (unsigned)which + 1u, lesson->in[t->style].hint[which]);
    t->hints += t->hints < LESSON_HINTS ? 1u : 0u;
    t->face = FACE_EXPLAINING;
    return true;
}

bool tutor_press(struct tutor *t, enum tutor_button button, bool *began_task) {
    bool changed = false;
    *began_task = false;
    if (button == TUTOR_OTHER_STYLE && t->stage != TUTOR_FREE) {
        t->other_style = !t->other_style;
        return true;
    }
    if (button == TUTOR_BACK) {
        changed = go_back(t);
    } else if (button == TUTOR_NEXT) {
        changed = go_on(t, began_task);
    } else if (button == TUTOR_HINT) {
        changed = give_hint(t);
    }
    t->other_style = changed ? false : t->other_style;
    return changed;
}

uint32_t tutor_stars_for(uint32_t hints) {
    return hints == 0 ? 3u : hints == 1 ? 2u : 1u;
}

void tutor_checked(struct tutor *t, const struct check_result *result) {
    if (t->stage != TUTOR_TASK) {
        return;
    }
    lessons_say_verdict(result, tutor_lesson(t), t->style, t->answer, sizeof t->answer);
    t->other_style = false;
    if (result->verdict == CHECK_RIGHT) {
        t->stage = TUTOR_SOLVED;
        t->face = FACE_CHEERING;
        t->stars = tutor_stars_for(t->hints);
    } else {
        t->face = FACE_PUZZLED;
    }
}

/* The bubble of a solved task: the praise, the stars, and what comes next. */
static void solved_words(const struct tutor *t, char *out) {
    bool last = t->lesson + 1u >= lessons_count(t->style);
    snprintf(out, TUTOR_WORDS, "%s\n\nYou earned %u of 3 stars.%s\n\n%s", t->answer, (unsigned)t->stars,
             t->stars < 3u ? " Solve it again without hints to get them all." : "",
             last ? "That was the last lesson. You are a real programmer now! Go and play: draw anything you like."
                  : "Press Next lesson when you are ready.");
}

void tutor_words(const struct tutor *t, char *out) {
    const struct lesson *lesson = tutor_lesson(t);
    enum logo_style other = t->style == STYLE_C ? STYLE_CLASSIC : STYLE_C;
    if (lesson == NULL) {
        snprintf(out, TUTOR_WORDS, "Free play! There is no task now: draw anything you like.\n\nThe buttons below open "
                                   "four programs of mine. Run them, then change their numbers and see what happens.");
    } else if (t->other_style && lesson->in[other].example == NULL) {
        snprintf(out, TUTOR_WORDS, "Classic Logo has no loop like this one. This lesson is only in the C-like course.");
    } else if (t->other_style) {
        snprintf(out, TUTOR_WORDS, "My example in %s looks like this:\n%s", other == STYLE_C ? "the C-like style" : "classic Logo",
                 lesson->in[other].example);
    } else if (t->stage == TUTOR_TELLING) {
        snprintf(out, TUTOR_WORDS, "%s", lesson->in[t->style].say[t->said < says(t) ? t->said : 0]);
    } else if (t->stage == TUTOR_SOLVED) {
        solved_words(t, out);
    } else {
        snprintf(out, TUTOR_WORDS, "Your task: %s%s%s", lesson->task, t->answer[0] != '\0' ? "\n\n" : "", t->answer);
    }
}
