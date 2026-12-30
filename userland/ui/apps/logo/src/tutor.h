/* tutor: what Quill the quokka is doing: telling a lesson's story bubble
 * by bubble, setting its task, giving hints, and answering a check. Also
 * free play, where there is no task and the gallery is offered. It says
 * which buttons stand under the bubble, what the bubble holds and which
 * face Quill wears. Pure. */
#ifndef RIO_LOGO_TUTOR_H
#define RIO_LOGO_TUTOR_H

#include <stdbool.h>
#include <stdint.h>

#include "taskcheck.h"
#include "lessons.h"
#include "program.h"

#define TUTOR_WORDS 900u
#define TUTOR_SLOTS 5u

enum tutor_stage {
    TUTOR_TELLING, /* the story, a bubble at a time */
    TUTOR_TASK,    /* the task is set */
    TUTOR_SOLVED,  /* and solved */
    TUTOR_FREE,    /* no lesson: free play */
};

enum tutor_face { FACE_EXPLAINING, FACE_CHEERING, FACE_PUZZLED, FACES };

enum tutor_button {
    TUTOR_NO_BUTTON,
    TUTOR_BACK,        /* the bubble before; from the first, nothing */
    TUTOR_NEXT,        /* the next bubble; after the last, the task */
    TUTOR_EXAMPLE,     /* the app puts the example in the editor and runs it */
    TUTOR_OTHER_STYLE, /* the example shown as the other style writes it, and back */
    TUTOR_HINT,
    TUTOR_CHECK,       /* the app checks the drawing and tells `tutor_checked` */
    TUTOR_NEXT_LESSON, /* the app opens the next lesson */
    TUTOR_LESSONS,     /* the app shows the lesson list */
    TUTOR_GALLERY,     /* and three more after it: the app opens that gallery program */
    TUTOR_BUTTONS = TUTOR_GALLERY + GALLERY_COUNT
};

struct tutor {
    enum logo_style style;
    uint32_t lesson;
    enum tutor_stage stage;
    uint32_t said;    /* which bubble of the story shows */
    uint32_t hints;   /* how many hints were asked for in this lesson */
    bool other_style; /* the bubble shows the example in the other style */
    enum tutor_face face;
    char answer[320]; /* the last hint or what was said to the last check; "" for none */
    uint32_t stars;   /* earned when the task was solved */
};

/* A lesson begun at its first bubble; past the course's end, free play. */
void tutor_open(struct tutor *t, enum logo_style style, uint32_t lesson);

/* Free play. */
void tutor_play(struct tutor *t, enum logo_style style);

/* The style changed: the same lesson and stage, told in the other style's words. */
void tutor_restyle(struct tutor *t, enum logo_style style);

/* The button in a slot under the bubble (0 to TUTOR_SLOTS - 1), or TUTOR_NO_BUTTON. */
enum tutor_button tutor_button_in(const struct tutor *t, uint32_t slot);

/* A button's words. */
const char *tutor_label(enum tutor_button button);

/* Back, Next, Hint and Other style pressed: what the tutor does by itself.
 * True when the bubble changed. `began_task`: Next just set the task (the
 * app then clears the field). The other buttons are the app's to act on. */
bool tutor_press(struct tutor *t, enum tutor_button button, bool *began_task);

/* The check's verdict taken: solved (cheering, stars counted) or not yet (puzzled, with what to look at). */
void tutor_checked(struct tutor *t, const struct check_result *result);

/* What the bubble holds now, into `out` (TUTOR_WORDS). */
void tutor_words(const struct tutor *t, char *out);

/* The lesson being taught, or NULL in free play. */
const struct lesson *tutor_lesson(const struct tutor *t);

/* The stars a task solved after so many hints earns: 3, 2, then 1. */
uint32_t tutor_stars_for(uint32_t hints);

#endif
