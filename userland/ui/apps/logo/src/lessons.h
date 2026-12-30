/* lessons: the course. Each lesson is a short story told by the tutor in a
 * few speech bubbles, an example to run with one press, and a task whose
 * drawing is checked (taskcheck.h). The story and the task are the same in
 * both styles; the code in them is written once for classic Logo and once
 * for the C-like style. The C-like course has one lesson more, for the
 * loop classic Logo does not have.
 *
 * All of it is this program's own: the texts, the tasks, the figures.
 * Also here: the small gallery of programs to open and change in free
 * play, and what the tutor says to each verdict of the check. Pure. */
#ifndef RIO_LOGO_LESSONS_H
#define RIO_LOGO_LESSONS_H

#include <stdint.h>

#include "taskcheck.h"
#include "program.h"

#define LESSONS_MAX 24u
#define LESSON_SAYS 3u
#define LESSON_HINTS 3u
#define GALLERY_COUNT 4u

/* What of a lesson is written in a style's own code. */
struct lesson_code {
    const char *say[LESSON_SAYS];   /* the story, bubble by bubble; NULL after the last */
    const char *example;            /* a program to run with one press */
    const char *model;              /* one right answer: its drawing is the task's figure. Never shown. */
    const char *hint[LESSON_HINTS]; /* from a nudge to nearly the answer, never the whole program */
};

struct lesson {
    const char *title;
    const char *task;
    struct check_spec spec;
    struct lesson_code in[STYLES];
};

struct gallery_piece {
    const char *title;
    const char *program[STYLES];
};

/* How many lessons the style's course has. */
uint32_t lessons_count(enum logo_style style);

/* A lesson of the style's course, or NULL past its end. */
const struct lesson *lessons_get(enum logo_style style, uint32_t index);

/* A gallery program, or NULL past GALLERY_COUNT. */
const struct gallery_piece *lessons_gallery(uint32_t index);

/* What the tutor says to a verdict, into `out`: praise for CHECK_RIGHT, else what is not right yet and what to look at. */
void lessons_say_verdict(const struct check_result *result, const struct lesson *lesson, enum logo_style style, char *out,
                         uint32_t room);

#endif
