#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_parts.h"
#include "taskcheck.h"
#include "message.h"
#include "runner.h"

#define SLICE_STEPS 2000u
#define SLICE_MS 8u         /* a slice at the speeds that show the turtle's way */
#define SLICE_AT_ONCE_MS 24u
#define WALK_MS_A_STEP 3.0  /* slow: about 330 steps a second */
#define WALK_MS_A_DEGREE 2.5
#define WALK_SHORTEST 50.0
#define WALK_LONGEST 1500.0

static struct turtle_segment model_segments[TURTLE_SEGMENTS_MAX];

void app_note(struct app *a, enum logbook_kind kind, const char *words, const char *more) {
    char line[LOGBOOK_BYTES * 2u];
    snprintf(line, sizeof line, "%s%s", words, more);
    logbook_add(&a->log, kind, line);
    a->stale = true;
}

static struct fieldview_pose pose_of(const struct turtle *t) {
    return (struct fieldview_pose){t->x, t->y, t->heading, t->colour, t->pen_down, !t->shown};
}

/* The square around the turtle as it is shown must be shown again. */
static void mark_turtle(struct app *a) {
    a->field_stale = fieldview_union(a->field_stale, fieldview_turtle_box(&a->field, a->shown.x, a->shown.y));
}

void app_sync_field(struct app *a) {
    mark_turtle(a);
    a->field_stale = fieldview_union(a->field_stale, fieldview_catch_up(&a->field, &a->turtle, a->turtle.segments));
    a->shown = pose_of(&a->turtle);
    a->walking = false;
    mark_turtle(a);
}

void app_stop(struct app *a, bool say) {
    if (a->running && say) {
        app_note(a, LOGBOOK_NOTE, "Stopped.", "");
    }
    a->running = a->holding = false;
    a->resting_until = 0;
    app_sync_field(a);
    a->stale = true;
}

void app_clear_field(struct app *a) {
    uint32_t wiped = a->turtle.wiped + 1u;
    app_stop(a, false);
    turtle_begin(&a->turtle, a->turtle.segment, a->turtle.room);
    a->turtle.wiped = wiped;
    app_sync_field(a);
}

void app_make_target(struct app *a) {
    const struct lesson *lesson = tutor_lesson(&a->tutor);
    const struct lesson_code *code = lesson != NULL ? &lesson->in[a->style] : NULL;
    struct turtle spare;
    struct logo_error e;
    a->has_target = false;
    if (code == NULL || code->model == NULL) {
        return;
    }
    turtle_begin(&spare, model_segments, TURTLE_SEGMENTS_MAX);
    if (runner_draw(a->style, lesson->spec.own ? code->example : code->model, &spare, &e)) {
        figure_from(&a->target, spare.segment, spare.segments);
        a->has_target = true;
    }
}

void app_open_lesson(struct app *a, uint32_t lesson) {
    tutor_open(&a->tutor, a->style, lesson);
    app_make_target(a);
    app_clear_field(a);
    a->card = CARD_NONE;
    a->stale = true;
}

void app_free_play(struct app *a) {
    tutor_play(&a->tutor, a->style);
    a->has_target = false;
    a->card = CARD_NONE;
    a->stale = true;
}

void app_check(struct app *a, bool asked) {
    const struct lesson *lesson = tutor_lesson(&a->tutor);
    struct check_result result;
    if (lesson == NULL || a->tutor.stage != TUTOR_TASK || !a->has_target) {
        return;
    }
    result = check_drawing(&lesson->spec, &a->target, a->turtle.segment, a->turtle.segments, &a->program);
    if (result.verdict != CHECK_RIGHT && !asked) {
        return;
    }
    tutor_checked(&a->tutor, &result);
    a->stale = true;
    if (result.verdict == CHECK_RIGHT && progress_earn(&a->progress, a->tutor.lesson, a->tutor.stars) &&
        a->progress_file[0] != '\0') {
        (void)progress_save(a->progress_file, &a->progress);
    }
}

/* A mistake said in the log, and the tutor looks puzzled about it. */
static void say_mistake(struct app *a, struct logo_error *e) {
    char said[MESSAGE_MAX];
    e->style = a->style;
    message_of(e, a->ran_from_editor, said, sizeof said);
    app_note(a, e->kind == LOGO_W_ASSIGN_IN_CONDITION ? LOGBOOK_NOTE : LOGBOOK_ERROR, said, "");
    if (a->tutor.stage != TUTOR_SOLVED && e->kind != LOGO_W_ASSIGN_IN_CONDITION) {
        a->tutor.face = FACE_PUZZLED;
    }
}

/* A text compiled and made ready to run. `library`: the text whose taught words it may use, or NULL. */
static void start(struct app *a, const char *library, const char *text, bool from_editor) {
    struct logo_error e;
    app_stop(a, false);
    a->ran_from_editor = from_editor;
    if (from_editor) {
        logo_program_reset(&a->program);
        logo_machine_begin(&a->machine, &a->program, &a->turtle, (uint32_t)a->clock() | 1u);
    }
    if (!logo_compile_as(a->style, &a->program, library, text, &e)) {
        say_mistake(a, &e);
        return;
    }
    if (e.kind != LOGO_FINE) {
        say_mistake(a, &e);
    }
    logo_start(&a->machine);
    a->running = true;
    a->tutor.face = a->tutor.stage == TUTOR_SOLVED ? a->tutor.face : FACE_EXPLAINING;
}

void app_run_editor(struct app *a) {
    start(a, NULL, a->editor.text, true);
}

void app_run_line(struct app *a, const char *line) {
    char whole[CMDLINE_BYTES + 2u];
    size_t n = strlen(line);
    bool unfinished = a->style == STYLE_C && n > 0 && line[n - 1u] != ';' && line[n - 1u] != '}';
    snprintf(whole, sizeof whole, "%s%s", line, unfinished ? ";" : "");
    app_note(a, LOGBOOK_RAN, "> ", line);
    start(a, a->editor.text, whole, false);
}

/* How far the turtle turns from one heading to another, the short way round, in degrees. */
static double turn_between(double from, double to) {
    double turn = fmod(to - from, 360.0);
    return turn > 180.0 ? turn - 360.0 : turn < -180.0 ? turn + 360.0 : turn;
}

/* The shown turtle sets out for where the real one is. False when there is no way to show (a wipe, a jump, nothing moved). */
static bool begin_walk(struct app *a) {
    struct fieldview_pose to = pose_of(&a->turtle);
    double distance = hypot(to.x - a->shown.x, to.y - a->shown.y), turn = fabs(turn_between(a->shown.heading, to.heading));
    double ms = distance * WALK_MS_A_STEP + turn * WALK_MS_A_DEGREE;
    bool nothing = distance < 0.5 && turn < 0.5 && to.hidden == a->shown.hidden;
    if (a->field.wiped != a->turtle.wiped || to.hidden || nothing || distance > 2000.0) {
        app_sync_field(a);
        return false;
    }
    a->from = a->shown, a->to = to;
    a->walk_ms = (uint32_t)fmax(WALK_SHORTEST, fmin(WALK_LONGEST, ms));
    a->walk_began = a->clock();
    a->walking = true;
    return true;
}

/* The part of the field the line from where the walk began to where the turtle is shown lies in. */
static struct canvas_rect walked_box(const struct app *a) {
    int32_t x1, y1, x2, y2, margin = TURTLE_PEN_MAX + 2;
    fieldview_pixel(&a->field, a->from.x, a->from.y, &x1, &y1);
    fieldview_pixel(&a->field, a->shown.x, a->shown.y, &x2, &y2);
    return canvas_clip(&a->field.picture, (struct canvas_rect){(x1 < x2 ? x1 : x2) - margin, (y1 < y2 ? y1 : y2) - margin,
                                                               (x1 < x2 ? x2 - x1 : x1 - x2) + 2 * margin,
                                                               (y1 < y2 ? y2 - y1 : y1 - y2) + 2 * margin});
}

/* The shown turtle a little further on its way; at its end the line is in the picture and, step by step, the run holds. */
static void walk_on(struct app *a) {
    double share = fmin(1.0, (double)(a->clock() - a->walk_began) / (double)(a->walk_ms > 0 ? a->walk_ms : 1u));
    mark_turtle(a);
    a->shown = a->to;
    a->shown.x = a->from.x + (a->to.x - a->from.x) * share;
    a->shown.y = a->from.y + (a->to.y - a->from.y) * share;
    a->shown.heading = a->from.heading + turn_between(a->from.heading, a->to.heading) * share;
    mark_turtle(a);
    a->field_stale = fieldview_union(a->field_stale, walked_box(a));
    if (share >= 1.0) {
        app_sync_field(a);
        a->holding = a->speed == SPEED_STEP;
        a->stale = a->stale || a->holding;
    }
}

/* What the program printed taken into the log. */
static void take_output(struct app *a) {
    if (a->machine.out_n > 0) {
        app_note(a, LOGBOOK_PRINTED, a->machine.out, "");
        a->machine.out_n = 0;
    }
}

/* The run's end: by itself (the drawing is then checked) or by a mistake. */
static void end_run(struct app *a, bool failed) {
    a->running = a->holding = false;
    app_sync_field(a);
    a->stale = true;
    if (failed) {
        say_mistake(a, &a->machine.error);
    } else {
        app_check(a, false);
    }
}

/* One slice of the machine. True when this tick may give it another. */
static bool slice(struct app *a) {
    bool watch = a->speed == SPEED_STEP || a->speed == SPEED_SLOW;
    enum logo_status status = logo_run(&a->machine, SLICE_STEPS, watch);
    take_output(a);
    if (status == LOGO_DONE || status == LOGO_FAILED) {
        end_run(a, status == LOGO_FAILED);
        return false;
    }
    if (status == LOGO_WAITING && a->speed != SPEED_AT_ONCE) {
        a->resting_until = a->clock() + (uint64_t)a->machine.waiting * 1000u / 60u;
        return false;
    }
    return !(status == LOGO_MOVED && begin_walk(a));
}

void app_tick(struct app *a) {
    uint64_t until = a->clock() + (a->speed == SPEED_AT_ONCE ? SLICE_AT_ONCE_MS : SLICE_MS);
    if (a->walking) {
        walk_on(a);
    }
    if (!a->running || a->walking || a->holding || a->clock() < a->resting_until) {
        return;
    }
    while (slice(a) && a->clock() < until) {
    }
    if (a->running && !a->walking) {
        app_sync_field(a);
    }
}

int app_patience(const struct app *a) {
    uint64_t now = a->clock();
    if (a->walking) {
        return 16;
    }
    if (!a->running || a->holding) {
        return 1000;
    }
    return now < a->resting_until ? (int)(a->resting_until - now > 100u ? 100u : a->resting_until - now) : 0;
}
