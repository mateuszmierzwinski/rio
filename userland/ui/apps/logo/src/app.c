#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_parts.h"
#include "keys.h"
#include "layout.h"

#define UNSAVED "Your program has changes that are not saved. Go on and lose them?"

static struct turtle_segment segments[TURTLE_SEGMENTS_MAX];

/* The first lesson with no star yet; the course's length (free play) when all have one. */
static uint32_t first_unsolved(const struct app *a) {
    uint32_t lesson = 0;
    while (lesson < lessons_count(a->style) && a->progress.stars[lesson] > 0) {
        lesson++;
    }
    return lesson;
}

bool app_begin(struct app *a, const char *home, uint64_t (*clock)(void)) {
    memset(a, 0, sizeof *a);
    a->clock = clock;
    a->speed = SPEED_SLOW;
    snprintf(a->home, sizeof a->home, "%s", home != NULL ? home : "");
    turtle_begin(&a->turtle, segments, TURTLE_SEGMENTS_MAX);
    logo_machine_begin(&a->machine, &a->program, &a->turtle, (uint32_t)clock() | 1u);
    if (!fieldview_begin(&a->field, LAYOUT_FIELD_W, LAYOUT_FIELD_H)) {
        return false;
    }
    a->frame = a->field.picture;
    a->frame.px = malloc((size_t)LAYOUT_FIELD_W * LAYOUT_FIELD_H * 4u);
    if (a->frame.px == NULL) {
        fieldview_end(&a->field);
        return false;
    }
    if (progress_path(home, a->progress_file, sizeof a->progress_file)) {
        (void)progress_load(a->progress_file, &a->progress);
    }
    app_open_lesson(a, first_unsolved(a));
    a->field_stale = (struct canvas_rect){0, 0, LAYOUT_FIELD_W, LAYOUT_FIELD_H};
    app_note(a, LOGBOOK_NOTE, "Welcome! Type a command in the line above, or write a program on the right.", "");
    return true;
}

void app_end(struct app *a) {
    fieldview_end(&a->field);
    free(a->frame.px);
    a->frame.px = NULL;
}

/* Something that would lose unsaved changes: asked about first when there are any, else done at once. */
static enum app_request carry_out(struct app *a, enum app_pending pending, uint32_t index) {
    a->pending_index = index;
    if (a->editor.modified && a->editor.n > 0) {
        app_ask(a, pending, UNSAVED);
        return ASK_NOTHING;
    }
    a->pending = pending;
    return app_answer(a, true);
}

static void set_style(struct app *a, enum logo_style style) {
    if (style == a->style) {
        return;
    }
    app_stop(a, false);
    a->style = style;
    tutor_restyle(&a->tutor, style);
    app_make_target(a);
    if (!a->editor.modified) {
        app_take_text(a, "");
        a->path[0] = '\0';
    }
    logo_program_reset(&a->program);
    logo_machine_begin(&a->machine, &a->program, &a->turtle, (uint32_t)a->clock() | 1u);
    app_note(a, LOGBOOK_NOTE, "The turtle now listens to ", style == STYLE_C ? "the C-like style." : "classic Logo.");
}

/* ── commands ────────────────────────────────────────────────────────── */

static enum app_request do_new(struct app *a) { return carry_out(a, PENDING_NEW, 0); }
static enum app_request do_open(struct app *a) { return carry_out(a, PENDING_OPEN, 0); }
static enum app_request do_save(struct app *a) { return app_save(a); }
static enum app_request do_save_as(struct app *a) { (void)a; return ASK_SAVE_AS; }
static enum app_request do_save_picture(struct app *a) { (void)a; return ASK_SAVE_PICTURE; }
static enum app_request do_quit(struct app *a) { return carry_out(a, PENDING_QUIT, 0); }

static enum app_request do_run(struct app *a) {
    app_note(a, LOGBOOK_RAN, "> ", "Run the program");
    app_run_editor(a);
    return ASK_NOTHING;
}

static enum app_request do_stop(struct app *a) {
    app_stop(a, true);
    return ASK_NOTHING;
}

static enum app_request do_clear(struct app *a) {
    app_clear_field(a);
    return ASK_NOTHING;
}

static enum app_request do_next_step(struct app *a) {
    a->holding = false;
    return ASK_NOTHING;
}

static enum app_request do_lessons(struct app *a) {
    a->card = CARD_LESSONS;
    return ASK_NOTHING;
}

static enum app_request do_free_play(struct app *a) {
    app_free_play(a);
    return ASK_NOTHING;
}

static enum app_request do_next_lesson(struct app *a) {
    uint32_t next = a->tutor.stage == TUTOR_FREE ? 0u : a->tutor.lesson + 1u;
    app_open_lesson(a, next);
    return ASK_NOTHING;
}

static enum app_request do_previous_lesson(struct app *a) {
    uint32_t count = lessons_count(a->style);
    app_open_lesson(a, a->tutor.stage == TUTOR_FREE ? count - 1u : a->tutor.lesson > 0 ? a->tutor.lesson - 1u : 0u);
    return ASK_NOTHING;
}

static enum app_request do_style_classic(struct app *a) {
    set_style(a, STYLE_CLASSIC);
    return ASK_NOTHING;
}

static enum app_request do_style_c(struct app *a) {
    set_style(a, STYLE_C);
    return ASK_NOTHING;
}

static enum app_request do_grid(struct app *a) {
    a->grid = !a->grid;
    fieldview_set_grid(&a->field, a->grid, &a->turtle);
    a->field_stale = (struct canvas_rect){0, 0, LAYOUT_FIELD_W, LAYOUT_FIELD_H};
    return ASK_NOTHING;
}

static enum app_request do_coordinates(struct app *a) {
    a->coordinates = !a->coordinates;
    return ASK_NOTHING;
}

static enum app_request do_help(struct app *a) {
    a->card = CARD_HELP;
    return ASK_NOTHING;
}

typedef enum app_request (*command_fn)(struct app *);

static const command_fn commands[DO_COMMANDS] = {
    [DO_NEW] = do_new, [DO_OPEN] = do_open, [DO_SAVE] = do_save, [DO_SAVE_AS] = do_save_as,
    [DO_SAVE_PICTURE] = do_save_picture, [DO_QUIT] = do_quit, [DO_RUN] = do_run, [DO_STOP] = do_stop,
    [DO_CLEAR] = do_clear, [DO_NEXT_STEP] = do_next_step, [DO_LESSONS] = do_lessons, [DO_FREE_PLAY] = do_free_play,
    [DO_NEXT_LESSON] = do_next_lesson, [DO_PREVIOUS_LESSON] = do_previous_lesson,
    [DO_STYLE_CLASSIC] = do_style_classic, [DO_STYLE_C] = do_style_c, [DO_GRID] = do_grid,
    [DO_COORDINATES] = do_coordinates, [DO_HELP] = do_help,
};

enum app_request app_command(struct app *a, enum app_command command) {
    a->stale = true;
    if (command >= DO_SPEED && command < DO_SPEED + SPEEDS) {
        a->speed = (enum app_speed)(command - DO_SPEED);
        a->holding = false;
        return ASK_NOTHING;
    }
    return command < DO_COMMANDS && commands[command] != NULL ? commands[command](a) : ASK_NOTHING;
}

/* ── presses ─────────────────────────────────────────────────────────── */

/* A button under the tutor's bubble. */
static enum app_request press_tutor(struct app *a, enum tutor_button button) {
    bool began_task = false;
    a->stale = true;
    if (button >= TUTOR_GALLERY && button < TUTOR_BUTTONS) {
        return carry_out(a, PENDING_GALLERY, (uint32_t)button - TUTOR_GALLERY);
    }
    if (button == TUTOR_EXAMPLE) {
        return carry_out(a, PENDING_EXAMPLE, 0);
    }
    if (button == TUTOR_CHECK) {
        app_check(a, true);
    } else if (button == TUTOR_NEXT_LESSON) {
        app_open_lesson(a, a->tutor.lesson + 1u);
    } else if (button == TUTOR_LESSONS) {
        a->card = CARD_LESSONS;
    } else if (tutor_press(&a->tutor, button, &began_task) && began_task) {
        app_clear_field(a);
    }
    return ASK_NOTHING;
}

/* A press in the editor: the caret goes there, and the keys are the editor's from now on. */
static void press_editor(struct app *a, int32_t x, int32_t y) {
    uint32_t row, column;
    layout_editor_cell(x, y, &row, &column);
    textarea_place(&a->editor, a->editor.top + row, column);
    a->focus = FOCUS_EDITOR;
}

/* A press on the window with no card over it. */
static enum app_request press_window(struct app *a, struct layout_hit hit, int32_t x, int32_t y) {
    static const uint8_t command_of[PARTS] = {[PART_CLEAR] = DO_CLEAR, [PART_NEXT_STEP] = DO_NEXT_STEP,
                                              [PART_RUN] = DO_RUN, [PART_STOP] = DO_STOP};
    if (hit.part == PART_SPEED) {
        return app_command(a, (enum app_command)(DO_SPEED + hit.index));
    }
    if (hit.part == PART_STYLE) {
        return app_command(a, hit.index == 0 ? DO_STYLE_CLASSIC : DO_STYLE_C);
    }
    if (hit.part == PART_TUTOR_BUTTON) {
        return press_tutor(a, tutor_button_in(&a->tutor, hit.index));
    }
    if (hit.part == PART_EDITOR) {
        press_editor(a, x, y);
    } else if (hit.part == PART_CMDLINE || hit.part == PART_FIELD || hit.part == PART_LOG) {
        a->focus = FOCUS_LINE;
    }
    return command_of[hit.part] != DO_NOTHING ? app_command(a, (enum app_command)command_of[hit.part]) : ASK_NOTHING;
}

/* A press while a card lies over the window: an answer, a lesson, or the card put away. */
static enum app_request press_card(struct app *a, int32_t x, int32_t y) {
    bool large = a->card != CARD_QUESTION;
    uint32_t lessons = a->card == CARD_LESSONS ? lessons_count(a->style) : 0u;
    struct layout_hit hit = layout_card_at(large, lessons, x, y);
    if (a->card == CARD_QUESTION) {
        return hit.part == PART_CARD_ANSWER ? app_answer(a, hit.index == 0) : ASK_NOTHING;
    }
    if (hit.part == PART_CARD_LESSON) {
        app_open_lesson(a, hit.index);
    } else if (hit.part == PART_CARD_CLOSE || hit.part == PART_NONE) {
        a->card = CARD_NONE;
    }
    return ASK_NOTHING;
}

enum app_request app_press(struct app *a, int32_t x, int32_t y) {
    a->stale = true;
    return a->card != CARD_NONE ? press_card(a, x, y) : press_window(a, layout_at(x, y), x, y);
}

/* ── keys ────────────────────────────────────────────────────────────── */

struct shortcut {
    uint32_t key;
    uint8_t command;
};

/* A key with Control held. */
static enum app_request shortcut_key(struct app *a, uint32_t keysym) {
    static const struct shortcut shortcuts[] = {{'r', DO_RUN}, {KEY_RETURN, DO_RUN}, {'s', DO_SAVE}, {'o', DO_OPEN},
                                                {'n', DO_NEW}, {'l', DO_LESSONS}, {'q', DO_QUIT}, {'g', DO_GRID},
                                                {'.', DO_STOP}, {' ', DO_NEXT_STEP}};
    for (uint32_t i = 0; i < sizeof shortcuts / sizeof shortcuts[0]; i++) {
        if (shortcuts[i].key == keys_lower(keysym)) {
            return app_command(a, (enum app_command)shortcuts[i].command);
        }
    }
    if (keys_lower(keysym) == 'e') {
        a->focus = a->focus == FOCUS_EDITOR ? FOCUS_LINE : FOCUS_EDITOR;
        a->stale = true;
    }
    return ASK_NOTHING;
}

/* A key while a card lies over the window: Return says yes, Escape no; any of the two puts a page away. */
static enum app_request card_key(struct app *a, uint32_t keysym) {
    bool yes = keysym == KEY_RETURN || keysym == KEY_KEYPAD_ENTER;
    if (!yes && keysym != KEY_ESCAPE) {
        return ASK_NOTHING;
    }
    a->stale = true;
    if (a->card == CARD_QUESTION) {
        return app_answer(a, yes);
    }
    a->card = CARD_NONE;
    return ASK_NOTHING;
}

/* A key for the command line: Return runs the line, Tab goes over to the editor. */
static void line_key(struct app *a, uint32_t keysym) {
    char line[CMDLINE_BYTES];
    enum cmdline_change change = keysym == KEY_TAB ? CMDLINE_AS_IT_WAS : cmdline_key(&a->line, keysym);
    if (keysym == KEY_TAB) {
        a->focus = FOCUS_EDITOR;
        a->stale = true;
    } else if (change == CMDLINE_ENTERED) {
        cmdline_take(&a->line, line);
        app_run_line(a, line);
    }
    a->stale = a->stale || change != CMDLINE_AS_IT_WAS;
}

/* A key going down with no card and no Control. */
static enum app_request plain_key(struct app *a, uint32_t keysym) {
    if (keysym == KEY_ESCAPE) {
        return app_command(a, DO_STOP);
    }
    if (keysym == KEY_F1 || keysym == KEY_F5) {
        return app_command(a, keysym == KEY_F1 ? DO_HELP : DO_RUN);
    }
    if (a->focus == FOCUS_EDITOR) {
        a->stale = textarea_key(&a->editor, keysym, LAYOUT_EDITOR_ROWS) != TEXTAREA_AS_IT_WAS || a->stale;
    } else {
        line_key(a, keysym);
    }
    return ASK_NOTHING;
}

enum app_request app_key(struct app *a, uint32_t keysym, bool down) {
    if (keysym == KEY_CONTROL_L || keysym == KEY_CONTROL_R) {
        a->control = down;
        return ASK_NOTHING;
    }
    if (!down) {
        return ASK_NOTHING;
    }
    if (a->card != CARD_NONE) {
        return card_key(a, keysym);
    }
    return a->control ? shortcut_key(a, keysym) : plain_key(a, keysym);
}
