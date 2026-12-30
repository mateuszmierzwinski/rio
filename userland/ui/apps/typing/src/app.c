#include "app.h"

#include <string.h>

#include "compose.h"
#include "keys.h"
#include "stats.h"
#include "weak.h"

#define PRACTICE_CHOICES 3u
#define TEST_CHOICES 2u
#define IDLE_MS 2000
#define CLOCK_MS 500

static const uint32_t practice_length[PRACTICE_CHOICES] = {120, 300, 600};
static const int64_t test_ms[TEST_CHOICES] = {60000, 180000};

static struct progress_learner *learner(struct app *a) {
    return progress_current(a->progress);
}

const struct progress_learner *app_learner(const struct app *a) {
    return &a->progress->learner[a->progress->current < a->progress->learners ? a->progress->current : 0];
}

uint32_t app_reached(const struct app *a) {
    const struct progress_learner *l = app_learner(a);
    uint32_t reached = 0;
    for (uint32_t i = 0; i < COURSE_LESSONS; i++) {
        if (l->stars[i] != 0) {
            reached = i;
        }
    }
    return reached;
}

/* The first lesson not passed yet that may be started: where the list's mark begins. */
static uint32_t next_lesson(const struct app *a) {
    const struct progress_learner *l = app_learner(a);
    uint32_t next = 0;
    while (next + 1u < COURSE_LESSONS && l->stars[next] != 0) {
        next++;
    }
    return next;
}

static void show_the_lessons(struct app *a) {
    a->screen = APP_LESSONS;
    a->mode = APP_LESSON;
    a->paused = false;
    a->lesson = next_lesson(a);
}

void app_init(struct app *a, struct progress *progress, uint32_t seed) {
    memset(a, 0, sizeof *a);
    a->progress = progress;
    a->seed = seed != 0 ? seed : 1u;
    (void)learner(a);
    show_the_lessons(a);
    if (progress->learners > 1u) {
        a->screen = APP_LEARNER;
    }
}

/* A fresh seed for the next composed text. */
static uint32_t next_seed(struct app *a) {
    a->seed = a->seed * 1664525u + 1013904223u;
    return a->seed;
}

/* The text taken as the drill to type, cut into the screen's lines. */
static void take_the_text(struct app *a, const char *text) {
    drill_begin(&a->drill, text);
    a->lines = layout_wrap(a->drill.text, a->drill.length, LAYOUT_TEXT_COLUMNS, a->line, LAYOUT_LINES_MAX);
    a->flash_until_ms = 0;
}

/* A text composed for the keys up to lesson `upto`, leaning to the learner's weak keys when asked. */
static void compose_a_text(struct app *a, uint32_t upto, bool lean, uint32_t length) {
    static uint32_t weight[KEYSET_CODES];
    char text[DRILL_TEXT_MAX];
    struct compose_request request = {course_keys(upto), lean ? weight : NULL, next_seed(a), length};
    const struct progress_learner *l = app_learner(a);
    weak_weights(l->hits, l->misses, &request.keys, weight);
    (void)compose_text(&request, text, sizeof text);
    take_the_text(a, text);
}

/* The lesson's drill `part` made the one to type. */
static void start_the_part(struct app *a, uint32_t part) {
    const struct course_drill *drill = &course_lesson(a->lesson)->drill[part];
    a->part = part;
    if (drill->kind == COURSE_WORDS) {
        compose_a_text(a, a->lesson, false, COURSE_WORDS_LENGTH);
    } else {
        take_the_text(a, drill->text);
    }
}

/* The next stretch of a practice: as much as is left, a chunk at the most. */
static void start_a_practice_text(struct app *a) {
    uint32_t length = a->left < APP_TEXT_CHUNK ? a->left : APP_TEXT_CHUNK;
    a->left -= length;
    compose_a_text(a, app_reached(a), true, length);
}

/* Typing begins: a lesson's first drill, a practice of the chosen length or a test of the chosen time. */
static void start_typing(struct app *a) {
    memset(&a->tally, 0, sizeof a->tally);
    memset(&a->confetti, 0, sizeof a->confetti);
    a->screen = APP_DRILL;
    a->paused = false;
    if (a->mode == APP_LESSON) {
        start_the_part(a, 0);
    } else if (a->mode == APP_PRACTICE) {
        a->left = practice_length[a->choice < PRACTICE_CHOICES ? a->choice : 0];
        start_a_practice_text(a);
    } else {
        a->limit_ms = test_ms[a->choice < TEST_CHOICES ? a->choice : 0];
        compose_a_text(a, app_reached(a), false, APP_TEXT_CHUNK);
    }
}

/* What was struck goes to the learner's counts, and the progress wants writing. */
static void bank_the_keys(struct app *a) {
    progress_add_keys(learner(a), a->tally.struck, a->tally.missed);
    memset(a->tally.struck, 0, sizeof a->tally.struck);
    memset(a->tally.missed, 0, sizeof a->tally.missed);
    a->unsaved = true;
}

/* The figures of what was just typed. */
static struct app_result measure(const struct app *a) {
    struct app_result r = {0};
    r.wpm = stats_wpm(a->tally.hits, a->tally.ms);
    r.accuracy = stats_accuracy(a->tally.hits, a->tally.misses);
    r.ms = a->tally.ms;
    r.passed = true;
    (void)weak_most_missed(a->tally.missed, r.missed, APP_MISSED_MOST);
    if (a->mode == APP_LESSON) {
        r.wanted_wpm = course_wanted_wpm(a->lesson);
        r.stars = stats_stars(r.accuracy, r.wpm, r.wanted_wpm);
        r.passed = r.stars != 0;
    }
    return r;
}

/* The typing is over: measured, kept in the progress, shown, and celebrated when there is reason. */
static void finish(struct app *a, int64_t now_ms) {
    struct canvas_rect card = layout_card();
    a->result = measure(a);
    if (a->mode == APP_LESSON) {
        progress_keep_lesson(learner(a), a->lesson, a->result.stars, a->result.wpm);
    } else if (a->mode == APP_TEST) {
        a->result.best = progress_keep_test(learner(a), a->choice, a->result.wpm);
    }
    bank_the_keys(a);
    a->screen = APP_RESULT;
    if ((a->mode == APP_LESSON && a->result.passed) || a->result.best) {
        confetti_burst(&a->confetti, card.x + card.w / 2, card.y + 60, next_seed(a));
        a->confetti_next_ms = now_ms + CONFETTI_STEP_MS;
    }
}

/* A text is typed out: the lesson's next drill, more practice, more of the test, or the end. */
static void after_a_text(struct app *a, int64_t now_ms) {
    if (a->mode == APP_LESSON && a->part + 1u < course_drills(course_lesson(a->lesson))) {
        start_the_part(a, a->part + 1u);
    } else if (a->mode == APP_PRACTICE && a->left != 0) {
        start_a_practice_text(a);
    } else if (a->mode == APP_TEST) {
        compose_a_text(a, app_reached(a), false, APP_TEXT_CHUNK);
    } else {
        finish(a, now_ms);
    }
}

/* A character struck in a drill. */
static bool type(struct app *a, char ch, int64_t now_ms) {
    enum drill_step step = drill_type(&a->drill, &a->tally, ch, now_ms);
    if (step == DRILL_WRONG) {
        a->flash_until_ms = now_ms + APP_FLASH_MS;
    } else if (step == DRILL_RIGHT) {
        a->flash_until_ms = 0;
    } else if (step == DRILL_FINISHED) {
        after_a_text(a, now_ms);
    }
    return step != DRILL_IGNORED;
}

/* The drill left before its end: what was struck still counts for the learner's keys. */
static void leave_the_drill(struct app *a) {
    bank_the_keys(a);
    show_the_lessons(a);
}

/* A key while a drill shows: Escape pauses, and paused, Return goes on and Escape leaves. */
static bool drill_key(struct app *a, uint32_t keysym, int64_t now_ms) {
    bool enter = keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER;
    if (a->paused && keysym == KEY_ESCAPE) {
        leave_the_drill(a);
    } else if (a->paused && enter) {
        a->paused = false;
        drill_resume(&a->drill, now_ms);
    } else if (!a->paused && keysym == KEY_ESCAPE) {
        a->paused = true;
        a->tally.ms = drill_live_ms(&a->drill, &a->tally, now_ms);
        drill_resume(&a->drill, now_ms);
    } else if (!a->paused && keys_character(keysym) != 0) {
        return type(a, keys_character(keysym), now_ms);
    } else {
        return false;
    }
    return true;
}

/* The lesson explained, when the learner may start it. */
static bool open_the_lesson(struct app *a, uint32_t index) {
    if (index >= COURSE_LESSONS || !progress_unlocked(app_learner(a), index)) {
        return false;
    }
    a->lesson = index;
    a->mode = APP_LESSON;
    a->screen = APP_EXPLAIN;
    return true;
}

/* The mark in the lesson list moved by an arrow, staying inside the list. */
static bool move_the_mark(struct app *a, uint32_t keysym) {
    int32_t to = (int32_t)a->lesson;
    switch (keysym) {
    case KEY_LEFT:
        to -= 1;
        break;
    case KEY_RIGHT:
        to += 1;
        break;
    case KEY_UP:
        to -= LAYOUT_LESSON_COLUMNS;
        break;
    case KEY_DOWN:
        to += LAYOUT_LESSON_COLUMNS;
        break;
    default:
        return false;
    }
    if (to < 0 || to >= (int32_t)COURSE_LESSONS) {
        return false;
    }
    a->lesson = (uint32_t)to;
    return true;
}

struct app_buttons app_buttons(const struct app *a) {
    struct canvas_rect card = layout_card();
    bool next = a->mode == APP_LESSON && a->result.passed && a->lesson + 1u < COURSE_LESSONS;
    switch (a->screen) {
    case APP_EXPLAIN:
        return (struct app_buttons){{"Start"}, 1, 0, 556};
    case APP_RESULT:
        if (next) {
            return (struct app_buttons){{"Next", "Again", "Lessons"}, 3, 0, card.y + card.h - 64};
        }
        return (struct app_buttons){{"Again", "Lessons"}, 2, 0, card.y + card.h - 64};
    case APP_CHOICE:
        if (a->mode == APP_TEST) {
            return (struct app_buttons){{"1 minute", "3 minutes"}, TEST_CHOICES, a->choice, 330};
        }
        return (struct app_buttons){{"Short (120)", "Medium (300)", "Long (600)"}, PRACTICE_CHOICES, a->choice, 330};
    default:
        return (struct app_buttons){{NULL}, 0, 0, 0};
    }
}

/* A button of the result card: on, again, or back to the list. */
static void press_a_result_button(struct app *a, const char *label) {
    if (strcmp(label, "Next") == 0) {
        (void)open_the_lesson(a, a->lesson + 1u);
    } else if (strcmp(label, "Again") == 0 && a->mode == APP_LESSON) {
        a->screen = APP_EXPLAIN;
    } else if (strcmp(label, "Again") == 0) {
        start_typing(a);
    } else {
        show_the_lessons(a);
    }
}

/* Button `index` of the screen's row pressed. */
static bool press_a_button(struct app *a, uint32_t index) {
    struct app_buttons buttons = app_buttons(a);
    if (index >= buttons.count) {
        return false;
    }
    if (a->screen == APP_RESULT) {
        press_a_result_button(a, buttons.label[index]);
    } else {
        a->choice = a->screen == APP_CHOICE ? index : a->choice;
        start_typing(a);
    }
    return true;
}

/* The name written on the learner screen taken: that learner types from now on. */
static bool use_the_name(struct app *a) {
    if (progress_use(a->progress, a->name) == PROGRESS_NONE) {
        return false;
    }
    a->name[0] = '\0';
    a->unsaved = true;
    show_the_lessons(a);
    return true;
}

/* A key on the learner screen: the name is written, Return takes it, Escape leaves it. */
static bool learner_key(struct app *a, uint32_t keysym) {
    if (keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER) {
        return use_the_name(a);
    }
    if (keysym == KEY_ESCAPE) {
        a->name[0] = '\0';
        show_the_lessons(a);
        return true;
    }
    if (keysym == KEY_BACKSPACE) {
        return learner_name_erase(a->name);
    }
    return learner_name_type(a->name, keys_character(keysym));
}

/* A key on a screen with a row of buttons: Return presses the marked one, Escape goes back, arrows move a choice. */
static bool button_key(struct app *a, uint32_t keysym) {
    struct app_buttons buttons = app_buttons(a);
    bool chooses = a->screen == APP_CHOICE;
    if (keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER) {
        return press_a_button(a, buttons.marked);
    }
    if (keysym == KEY_ESCAPE) {
        show_the_lessons(a);
        return true;
    }
    if (chooses && keysym == KEY_LEFT && a->choice > 0) {
        a->choice--;
        return true;
    }
    if (chooses && keysym == KEY_RIGHT && a->choice + 1u < buttons.count) {
        a->choice++;
        return true;
    }
    return false;
}

bool app_key(struct app *a, uint32_t keysym, int64_t now_ms) {
    bool enter = keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER;
    switch (a->screen) {
    case APP_LESSONS:
        return enter ? open_the_lesson(a, a->lesson) : move_the_mark(a, keysym);
    case APP_DRILL:
        return drill_key(a, keysym, now_ms);
    case APP_LEARNER:
        return learner_key(a, keysym);
    default:
        return button_key(a, keysym);
    }
}

/* A press on the learner screen: on a learner's row, that learner types from now on. */
static bool press_a_learner(struct app *a, int32_t x, int32_t y) {
    int32_t row = layout_learner_at(a->progress->learners, x, y);
    if (row == LAYOUT_NONE) {
        return false;
    }
    a->progress->current = (uint32_t)row;
    a->name[0] = '\0';
    a->unsaved = true;
    show_the_lessons(a);
    return true;
}

bool app_press(struct app *a, int32_t x, int32_t y, int64_t now_ms) {
    struct app_buttons buttons = app_buttons(a);
    int32_t button = layout_button_at(buttons.count, buttons.y, x, y);
    (void)now_ms;
    if (a->screen == APP_LESSONS) {
        int32_t lesson = layout_lesson_at(COURSE_LESSONS, x, y);
        return lesson != LAYOUT_NONE && open_the_lesson(a, (uint32_t)lesson);
    }
    if (a->screen == APP_LEARNER) {
        return press_a_learner(a, x, y);
    }
    return button != LAYOUT_NONE && press_a_button(a, (uint32_t)button);
}

/* A menu item that leads to another screen; a drill under way is left as with Escape. */
static void go_to(struct app *a, enum app_screen screen, enum app_mode mode) {
    if (a->screen == APP_DRILL) {
        bank_the_keys(a);
    }
    show_the_lessons(a);
    a->screen = screen;
    a->mode = mode;
    a->choice = 0;
    a->name[0] = '\0';
}

void app_item(struct app *a, enum app_item item) {
    switch (item) {
    case APP_ITEM_LESSONS:
        go_to(a, APP_LESSONS, APP_LESSON);
        break;
    case APP_ITEM_PRACTICE:
        go_to(a, APP_CHOICE, APP_PRACTICE);
        break;
    case APP_ITEM_TEST:
        go_to(a, APP_CHOICE, APP_TEST);
        break;
    case APP_ITEM_LEARNER:
        go_to(a, APP_LEARNER, APP_LESSON);
        break;
    case APP_ITEM_AID:
        a->progress->aid_hidden = !a->progress->aid_hidden;
        a->unsaved = true;
        break;
    default:
        a->closing = true;
        break;
    }
}

static bool typing_now(const struct app *a) {
    return a->screen == APP_DRILL && !a->paused && a->drill.running;
}

bool app_flashes(const struct app *a, int64_t now_ms) {
    return a->screen == APP_DRILL && a->flash_until_ms != 0 && now_ms < a->flash_until_ms;
}

int64_t app_clock_ms(const struct app *a, int64_t now_ms) {
    int64_t typed = a->paused ? a->tally.ms : drill_live_ms(&a->drill, &a->tally, now_ms);
    if (a->mode != APP_TEST) {
        return typed;
    }
    return typed < a->limit_ms ? a->limit_ms - typed : 0;
}

/* The confetti moved on when its next step is due. */
static bool fly_the_confetti(struct app *a, int64_t now_ms) {
    if (!confetti_flies(&a->confetti) || now_ms < a->confetti_next_ms) {
        return false;
    }
    (void)confetti_step(&a->confetti);
    a->confetti_next_ms = now_ms + CONFETTI_STEP_MS;
    return true;
}

bool app_tick(struct app *a, int64_t now_ms) {
    bool changed = typing_now(a);
    if (changed && a->mode == APP_TEST && app_clock_ms(a, now_ms) == 0) {
        a->tally.ms = a->limit_ms;
        finish(a, now_ms);
    }
    if (a->flash_until_ms != 0 && now_ms >= a->flash_until_ms) {
        a->flash_until_ms = 0;
        changed = true;
    }
    return fly_the_confetti(a, now_ms) || changed;
}

int app_wait_ms(const struct app *a, int64_t now_ms) {
    if (confetti_flies(&a->confetti)) {
        return CONFETTI_STEP_MS;
    }
    if (app_flashes(a, now_ms)) {
        return (int)(a->flash_until_ms - now_ms);
    }
    return typing_now(a) ? CLOCK_MS : IDLE_MS;
}

bool app_take_unsaved(struct app *a) {
    bool unsaved = a->unsaved;
    a->unsaved = false;
    return unsaved;
}
