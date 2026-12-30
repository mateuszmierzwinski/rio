/* app: the tutor itself, without a window. Which screen shows, which
 * lesson and drill run, what a key, a press of the pointer, a menu item
 * and the clock do to that. The window hands these in and draws what is
 * here; nothing in here draws or reads a file, so all of it is tested on
 * the host. */
#ifndef RIO_TYPING_APP_H
#define RIO_TYPING_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "confetti.h"
#include "course.h"
#include "drill.h"
#include "layout.h"
#include "progress.h"

#define APP_BUTTONS_MAX 3u
#define APP_MISSED_MOST 3u
#define APP_FLASH_MS 350        /* how long the wanted key shows a wrong strike */
#define APP_TEXT_CHUNK 240u     /* characters composed at a time for practice and tests */

enum app_screen { APP_LESSONS, APP_EXPLAIN, APP_DRILL, APP_RESULT, APP_CHOICE, APP_LEARNER };
enum app_mode { APP_LESSON, APP_PRACTICE, APP_TEST };
enum app_item { APP_ITEM_LESSONS = 1, APP_ITEM_PRACTICE, APP_ITEM_TEST, APP_ITEM_LEARNER, APP_ITEM_AID, APP_ITEM_CLOSE };

/* What a finished lesson, practice or test came to. */
struct app_result {
    uint32_t wpm, accuracy, stars;
    uint32_t wanted_wpm;               /* what the lesson asked for; 0 outside the course */
    bool passed;                       /* a lesson: passed. Practice and tests: always */
    bool best;                         /* a speed test: the learner's best so far */
    int64_t ms;
    char missed[APP_MISSED_MOST + 1u]; /* the keys missed most, the worst first */
};

/* The row of buttons a screen shows. */
struct app_buttons {
    const char *label[APP_BUTTONS_MAX];
    uint32_t count;
    uint32_t marked; /* the one Return presses */
    int32_t y;
};

struct app {
    struct progress *progress;
    enum app_screen screen;
    enum app_mode mode;
    uint32_t lesson;  /* the lesson marked in the list, explained or typed */
    uint32_t part;    /* which of the lesson's drills */
    uint32_t choice;  /* the practice length or the test marked */
    struct drill drill;
    struct tally tally;
    struct layout_line line[LAYOUT_LINES_MAX];
    uint32_t lines;
    uint32_t left;    /* practice: characters still to come after this text */
    int64_t limit_ms; /* a test's length */
    bool paused;
    int64_t flash_until_ms;    /* 0: no wrong strike is showing */
    int64_t confetti_next_ms;
    struct app_result result;
    struct confetti confetti;
    char name[LEARNER_NAME_ROOM]; /* the name being written on the learner screen */
    uint32_t seed;
    bool unsaved;  /* the progress changed since it was last taken for writing */
    bool closing;
};

/* The tutor at its start: the lesson list of the current learner (made
 * when there is none), or the learner screen when there are several. */
void app_init(struct app *a, struct progress *progress, uint32_t seed);

/* A key going down at `now_ms`. True when what is shown changed. */
bool app_key(struct app *a, uint32_t keysym, int64_t now_ms);

/* The pointer's button going down at (x, y). True when what is shown changed. */
bool app_press(struct app *a, int32_t x, int32_t y, int64_t now_ms);

/* A menu item chosen. */
void app_item(struct app *a, enum app_item item);

/* The clock: a test's time running out, the wrong-strike mark fading, the
 * confetti flying. True when what is shown changed. */
bool app_tick(struct app *a, int64_t now_ms);

/* How long to wait for an event before the clock must be looked at again. */
int app_wait_ms(const struct app *a, int64_t now_ms);

/* Whether the progress must be written; asking takes the note away. */
bool app_take_unsaved(struct app *a);

/* The learner who types. */
const struct progress_learner *app_learner(const struct app *a);

/* The buttons of the screen that shows; none on a screen without. */
struct app_buttons app_buttons(const struct app *a);

/* The time a drill's clock shows: a test's time left, otherwise the time typed. */
int64_t app_clock_ms(const struct app *a, int64_t now_ms);

/* Whether the wanted key shows a wrong strike just now. */
bool app_flashes(const struct app *a, int64_t now_ms);

/* The last lesson the learner has passed, whose keys practice and tests use; 0 with none passed. */
uint32_t app_reached(const struct app *a);

#endif
