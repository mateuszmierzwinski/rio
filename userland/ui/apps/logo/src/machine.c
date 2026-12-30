#include "machine.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define DEGREES (3.14159265358979323846 / 180.0)
#define GO 100 /* a step done, nothing to say: on to the next */

typedef int (*step_fn)(struct logo_machine *m, const struct logo_step *s);

/* ── values ──────────────────────────────────────────────────────────── */

/* The run ends with this mistake, about this word. Always LOGO_FAILED. */
static int fail(struct logo_machine *m, enum logo_error_kind kind, const struct logo_step *s, const char *word) {
    m->error = (struct logo_error){.kind = kind, .line = s != NULL ? s->line : 0};
    snprintf(m->error.word, sizeof m->error.word, "%s", word != NULL ? word : "");
    return LOGO_FAILED;
}

static int push(struct logo_machine *m, const struct logo_step *s, struct logo_value v) {
    if (m->values >= LOGO_VALUES_MAX) {
        return fail(m, LOGO_E_TOO_MUCH_KEPT, s, NULL);
    }
    m->value[m->values++] = v;
    return GO;
}

/* A number as a value, when it is one a turtle can use. */
static int push_number(struct logo_machine *m, const struct logo_step *s, double number) {
    if (!(number == number) || number > LOGO_NUMBER_MAX || number < -LOGO_NUMBER_MAX) {
        return fail(m, LOGO_E_BAD_NUMBER, s, NULL);
    }
    return push(m, s, (struct logo_value){.kind = VALUE_NUMBER, .number = number});
}

static const char *text_of(const struct logo_machine *m, struct logo_value v) {
    return v.at < m->program->pooled ? m->program->pool + v.at : "";
}

/* The top value taken; a number 0 when there is none (a program the compiler would not write). */
static struct logo_value pop(struct logo_machine *m) {
    return m->values > 0 ? m->value[--m->values] : (struct logo_value){.kind = VALUE_NUMBER};
}

/* The top value taken as a number. False, the run failed, when it is a word. */
static bool pop_number(struct logo_machine *m, const struct logo_step *s, double *number) {
    struct logo_value v = pop(m);
    if (v.kind != VALUE_NUMBER) {
        (void)fail(m, LOGO_E_NOT_A_NUMBER, s, text_of(m, v));
        return false;
    }
    *number = v.number;
    return true;
}

/* ── arithmetic ──────────────────────────────────────────────────────── */

static double add(double a, double b) { return a + b; }
static double subtract(double a, double b) { return a - b; }
static double multiply(double a, double b) { return a * b; }
static double divide(double a, double b) { return a / b; }
static double remainder_of(double a, double b) { return fmod(a, b); }
static double less(double a, double b) { return a < b ? 1.0 : 0.0; }
static double greater(double a, double b) { return a > b ? 1.0 : 0.0; }
static double less_equal(double a, double b) { return a <= b ? 1.0 : 0.0; }
static double greater_equal(double a, double b) { return a >= b ? 1.0 : 0.0; }

typedef double (*two_fn)(double, double);

static const two_fn two[OP_COUNT] = {
    [OP_ADD] = add, [OP_SUB] = subtract, [OP_MUL] = multiply, [OP_DIV] = divide, [OP_MOD] = remainder_of,
    [OP_LESS] = less, [OP_GREATER] = greater, [OP_LESS_EQUAL] = less_equal, [OP_GREATER_EQUAL] = greater_equal,
};

/* Two numbers taken, one put back. */
static int step_two(struct logo_machine *m, const struct logo_step *s) {
    double a, b;
    if (!pop_number(m, s, &b) || !pop_number(m, s, &a)) {
        return LOGO_FAILED;
    }
    if ((s->op == OP_DIV || s->op == OP_MOD) && b == 0.0) {
        return fail(m, LOGO_E_DIVIDE_BY_ZERO, s, NULL);
    }
    return push_number(m, s, two[s->op](a, b));
}

/* Whether two values are the same: numbers by their size, words by their letters in any case. */
static bool same(const struct logo_machine *m, struct logo_value a, struct logo_value b) {
    if (a.kind == VALUE_NUMBER || b.kind == VALUE_NUMBER) {
        return a.kind == b.kind && a.number == b.number;
    }
    return strcasecmp(text_of(m, a), text_of(m, b)) == 0;
}

static int step_equal(struct logo_machine *m, const struct logo_step *s) {
    struct logo_value b = pop(m), a = pop(m);
    return push_number(m, s, same(m, a, b) == (s->op == OP_EQUAL) ? 1.0 : 0.0);
}

static double negate(double a) { return -a; }
static double not_of(double a) { return a == 0.0 ? 1.0 : 0.0; }
static double truth_of(double a) { return a != 0.0 ? 1.0 : 0.0; }

typedef double (*one_fn)(double);

static const one_fn one[OP_COUNT] = {[OP_NEG] = negate, [OP_NOT] = not_of, [OP_TRUTH] = truth_of, [OP_TRUNCATE] = trunc};

static int step_one(struct logo_machine *m, const struct logo_step *s) {
    double a;
    return pop_number(m, s, &a) ? push_number(m, s, one[s->op](a)) : LOGO_FAILED;
}

/* ── values written out and kept ─────────────────────────────────────── */

static int step_number(struct logo_machine *m, const struct logo_step *s) {
    return push_number(m, s, (uint32_t)s->arg < m->program->numbers ? m->program->number[s->arg] : 0.0);
}

static int step_text(struct logo_machine *m, const struct logo_step *s) {
    return push(m, s, (struct logo_value){.kind = s->op == OP_WORD ? VALUE_WORD : VALUE_LIST, .at = (uint32_t)s->arg});
}

static int step_global(struct logo_machine *m, const struct logo_step *s) {
    uint32_t name = (uint32_t)s->arg % LOGO_NAMES_MAX;
    return m->has[name] ? push(m, s, m->kept[name]) : fail(m, LOGO_E_NO_VALUE, s, m->program->name[name]);
}

static int step_set_global(struct logo_machine *m, const struct logo_step *s) {
    uint32_t name = (uint32_t)s->arg % LOGO_NAMES_MAX;
    m->kept[name] = pop(m);
    m->has[name] = true;
    return GO;
}

/* Where a word's own value lies among the values, or LOGO_VALUES_MAX when the step asks for none there is. */
static uint32_t local_at(const struct logo_machine *m, const struct logo_step *s) {
    uint32_t at = m->frames > 0 ? m->frame[m->frames - 1u].base + (uint32_t)s->arg : LOGO_VALUES_MAX;
    return at < m->values ? at : LOGO_VALUES_MAX;
}

static int step_local(struct logo_machine *m, const struct logo_step *s) {
    uint32_t at = local_at(m, s);
    return at < LOGO_VALUES_MAX ? push(m, s, m->value[at]) : fail(m, LOGO_E_NO_VALUE, s, NULL);
}

static int step_set_local(struct logo_machine *m, const struct logo_step *s) {
    struct logo_value v = pop(m);
    uint32_t at = local_at(m, s);
    if (at >= LOGO_VALUES_MAX) {
        return fail(m, LOGO_E_NO_VALUE, s, NULL);
    }
    m->value[at] = v;
    return GO;
}

static int step_reserve(struct logo_machine *m, const struct logo_step *s) {
    for (int32_t i = 0; i < s->arg; i++) {
        if (push_number(m, s, 0.0) != GO) {
            return LOGO_FAILED;
        }
    }
    return GO;
}

/* ── jumps, loops, words calling words ───────────────────────────────── */

static int step_jump(struct logo_machine *m, const struct logo_step *s) {
    m->at = (uint32_t)s->arg;
    return GO;
}

static int step_jump_false(struct logo_machine *m, const struct logo_step *s) {
    double truth;
    if (!pop_number(m, s, &truth)) {
        return LOGO_FAILED;
    }
    m->at = truth == 0.0 ? (uint32_t)s->arg : m->at;
    return GO;
}

static int step_repeat(struct logo_machine *m, const struct logo_step *s) {
    double times;
    if (!pop_number(m, s, &times)) {
        return LOGO_FAILED;
    }
    if (times < 1.0) {
        m->at = (uint32_t)s->arg;
        return GO;
    }
    if (m->loops >= LOGO_LOOPS_MAX) {
        return fail(m, LOGO_E_TOO_MUCH_KEPT, s, NULL);
    }
    m->loop[m->loops++] = (struct logo_loop){.left = times > 4e9 ? 4000000000u : (uint32_t)times, .turn = 1};
    return GO;
}

static int step_next(struct logo_machine *m, const struct logo_step *s) {
    struct logo_loop *loop = m->loops > 0 ? &m->loop[m->loops - 1u] : NULL;
    if (loop != NULL && --loop->left > 0) {
        loop->turn++;
        m->at = (uint32_t)s->arg;
    } else if (loop != NULL) {
        m->loops--;
    }
    return GO;
}

static int step_unloop(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    m->loops -= m->loops > 0 ? 1u : 0u;
    return GO;
}

static int step_call(struct logo_machine *m, const struct logo_step *s) {
    const struct logo_proc *proc = &m->program->proc[(uint32_t)s->arg % LOGO_PROCS_MAX];
    if (m->frames >= LOGO_FRAMES_MAX) {
        return fail(m, LOGO_E_TOO_DEEP, s, proc->name);
    }
    if (proc->entry < 0 || m->values < proc->params) {
        return fail(m, LOGO_E_NO_OUTPUT, s, proc->name);
    }
    m->frame[m->frames++] = (struct logo_frame){.back = m->at, .base = m->values - proc->params, .loops = m->loops,
                                                .proc = s->arg, .wants_value = s->op == OP_CALL_VALUE};
    m->at = (uint32_t)proc->entry;
    return GO;
}

/* The word being done is left: its values and loops dropped, the caller's step next. */
static const struct logo_frame *leave(struct logo_machine *m) {
    const struct logo_frame *frame = &m->frame[--m->frames];
    m->values = frame->base;
    m->loops = frame->loops;
    m->at = frame->back;
    return frame;
}

static int step_return(struct logo_machine *m, const struct logo_step *s) {
    const struct logo_frame *frame;
    if (m->frames == 0) {
        m->at = m->program->steps;
        return LOGO_DONE;
    }
    frame = leave(m);
    return frame->wants_value ? fail(m, LOGO_E_NO_OUTPUT, s, m->program->proc[(uint32_t)frame->proc % LOGO_PROCS_MAX].name) : GO;
}

static int step_output(struct logo_machine *m, const struct logo_step *s) {
    struct logo_value v = pop(m);
    if (m->frames == 0) {
        m->at = m->program->steps;
        return LOGO_DONE;
    }
    return leave(m)->wants_value ? push(m, s, v) : GO;
}

static int step_halt(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    m->at = m->program->steps;
    return LOGO_DONE;
}

/* ── the turtle's commands ───────────────────────────────────────────── */

static int moved(struct logo_machine *m, const struct logo_step *s, bool room) {
    return room ? LOGO_MOVED : fail(m, LOGO_E_TOO_MANY_LINES, s, NULL);
}

static int prim_forward(struct logo_machine *m, const struct logo_step *s) {
    double d;
    return pop_number(m, s, &d) ? moved(m, s, turtle_forward(m->turtle, d)) : LOGO_FAILED;
}

static int prim_back(struct logo_machine *m, const struct logo_step *s) {
    double d;
    return pop_number(m, s, &d) ? moved(m, s, turtle_forward(m->turtle, -d)) : LOGO_FAILED;
}

static int prim_right(struct logo_machine *m, const struct logo_step *s) {
    double d;
    if (!pop_number(m, s, &d)) {
        return LOGO_FAILED;
    }
    turtle_turn(m->turtle, d);
    return LOGO_MOVED;
}

static int prim_left(struct logo_machine *m, const struct logo_step *s) {
    double d;
    if (!pop_number(m, s, &d)) {
        return LOGO_FAILED;
    }
    turtle_turn(m->turtle, -d);
    return LOGO_MOVED;
}

static int prim_penup(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    m->turtle->pen_down = false;
    return GO;
}

static int prim_pendown(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    m->turtle->pen_down = true;
    return GO;
}

static int prim_home(struct logo_machine *m, const struct logo_step *s) {
    return moved(m, s, turtle_home(m->turtle));
}

static int prim_clean(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    turtle_clean(m->turtle);
    return LOGO_MOVED;
}

static int prim_clearscreen(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    turtle_clean(m->turtle);
    m->turtle->x = m->turtle->y = m->turtle->heading = 0.0;
    return LOGO_MOVED;
}

static int prim_hide(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    m->turtle->shown = false;
    return LOGO_MOVED;
}

static int prim_show(struct logo_machine *m, const struct logo_step *s) {
    (void)s;
    m->turtle->shown = true;
    return LOGO_MOVED;
}

/* A list of three numbers, [255 128 0], as a colour. False for anything else. */
static bool colour_of_list(const char *list, uint32_t *colour) {
    double r, g, b;
    char rest;
    if (sscanf(list, "%lf %lf %lf %c", &r, &g, &b, &rest) != 3) {
        return false;
    }
    if (!(r >= 0.0 && r <= 255.0 && g >= 0.0 && g <= 255.0 && b >= 0.0 && b <= 255.0)) {
        return false;
    }
    *colour = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    return true;
}

static int prim_setpencolor(struct logo_machine *m, const struct logo_step *s) {
    struct logo_value v = pop(m);
    const char *text = text_of(m, v);
    int named = v.kind == VALUE_WORD ? words_colour(text, strlen(text)) : -1;
    if (v.kind == VALUE_NUMBER && v.number >= 0.0 && v.number < WORDS_COLOURS) {
        m->turtle->colour = words_palette((uint32_t)v.number);
    } else if (named >= 0) {
        m->turtle->colour = words_palette((uint32_t)named);
    } else if (v.kind != VALUE_LIST || !colour_of_list(text, &m->turtle->colour)) {
        return fail(m, LOGO_E_BAD_COLOUR, s, v.kind == VALUE_NUMBER ? NULL : text);
    }
    return GO;
}

static int prim_setpenrgb(struct logo_machine *m, const struct logo_step *s) {
    double r, g, b;
    if (!pop_number(m, s, &b) || !pop_number(m, s, &g) || !pop_number(m, s, &r)) {
        return LOGO_FAILED;
    }
    if (!(r >= 0.0 && r < 256.0 && g >= 0.0 && g < 256.0 && b >= 0.0 && b < 256.0)) {
        return fail(m, LOGO_E_BAD_COLOUR, s, NULL);
    }
    m->turtle->colour = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
    return GO;
}

static int prim_setpensize(struct logo_machine *m, const struct logo_step *s) {
    double size;
    if (!pop_number(m, s, &size)) {
        return LOGO_FAILED;
    }
    turtle_pen_size(m->turtle, size);
    return GO;
}

static int prim_setxy(struct logo_machine *m, const struct logo_step *s) {
    double x, y;
    return pop_number(m, s, &y) && pop_number(m, s, &x) ? moved(m, s, turtle_go(m->turtle, x, y)) : LOGO_FAILED;
}

static int prim_setheading(struct logo_machine *m, const struct logo_step *s) {
    double heading;
    if (!pop_number(m, s, &heading)) {
        return LOGO_FAILED;
    }
    turtle_face(m->turtle, heading);
    return LOGO_MOVED;
}

static int prim_fill(struct logo_machine *m, const struct logo_step *s) {
    return moved(m, s, turtle_fill(m->turtle));
}

static int prim_wait(struct logo_machine *m, const struct logo_step *s) {
    double ticks;
    if (!pop_number(m, s, &ticks)) {
        return LOGO_FAILED;
    }
    m->waiting = ticks < 1.0 ? 0u : ticks > LOGO_WAIT_MAX ? (uint32_t)LOGO_WAIT_MAX : (uint32_t)ticks;
    return m->waiting > 0 ? LOGO_WAITING : GO;
}

/* A value as a child reads it: whole numbers without a point, others to four places. */
static void write_value(const struct logo_machine *m, struct logo_value v, char *out, size_t room) {
    if (v.kind != VALUE_NUMBER) {
        snprintf(out, room, "%s", text_of(m, v));
    } else if (v.number == floor(v.number) && fabs(v.number) < 1e15) {
        snprintf(out, room, "%.0f", v.number);
    } else {
        snprintf(out, room, "%.4g", v.number);
    }
}

/* What is printed waits in `out` to be taken; when it is full the step is put off until it was. */
static int prim_print(struct logo_machine *m, const struct logo_step *s) {
    char line[256];
    size_t n;
    (void)s;
    write_value(m, m->values > 0 ? m->value[m->values - 1u] : (struct logo_value){0}, line, sizeof line);
    n = strlen(line);
    if (m->out_n > 0 && m->out_n + n + 2u > LOGO_OUT_MAX) {
        m->at--, m->steps--;
        return LOGO_PAUSED;
    }
    (void)pop(m);
    memcpy(m->out + m->out_n, line, n);
    m->out[m->out_n + n] = '\n';
    m->out_n += (uint32_t)n + 1u;
    m->out[m->out_n] = '\0';
    return GO;
}

static int prim_repcount(struct logo_machine *m, const struct logo_step *s) {
    uint32_t outer = m->frames > 0 ? m->frame[m->frames - 1u].loops : 0u;
    return push_number(m, s, m->loops > outer ? (double)m->loop[m->loops - 1u].turn : 0.0);
}

static int prim_random(struct logo_machine *m, const struct logo_step *s) {
    double below;
    if (!pop_number(m, s, &below)) {
        return LOGO_FAILED;
    }
    m->seed ^= m->seed << 13, m->seed ^= m->seed >> 17, m->seed ^= m->seed << 5;
    return push_number(m, s, below < 1.0 ? 0.0 : floor(fmod((double)m->seed, floor(below))));
}

static int prim_sqrt(struct logo_machine *m, const struct logo_step *s) {
    double a;
    if (!pop_number(m, s, &a)) {
        return LOGO_FAILED;
    }
    return a < 0.0 ? fail(m, LOGO_E_BAD_NUMBER, s, "sqrt") : push_number(m, s, sqrt(a));
}

static int prim_sin(struct logo_machine *m, const struct logo_step *s) {
    double a;
    return pop_number(m, s, &a) ? push_number(m, s, sin(fmod(a, 360.0) * DEGREES)) : LOGO_FAILED;
}

static int prim_cos(struct logo_machine *m, const struct logo_step *s) {
    double a;
    return pop_number(m, s, &a) ? push_number(m, s, cos(fmod(a, 360.0) * DEGREES)) : LOGO_FAILED;
}

static int prim_xcor(struct logo_machine *m, const struct logo_step *s) {
    return push_number(m, s, m->turtle->x);
}

static int prim_ycor(struct logo_machine *m, const struct logo_step *s) {
    return push_number(m, s, m->turtle->y);
}

static int prim_heading(struct logo_machine *m, const struct logo_step *s) {
    return push_number(m, s, m->turtle->heading);
}

static const step_fn prims[W_COUNT] = {
    [W_FORWARD] = prim_forward, [W_BACK] = prim_back, [W_LEFT] = prim_left, [W_RIGHT] = prim_right,
    [W_PENUP] = prim_penup, [W_PENDOWN] = prim_pendown, [W_HOME] = prim_home, [W_CLEARSCREEN] = prim_clearscreen,
    [W_CLEAN] = prim_clean, [W_HIDETURTLE] = prim_hide, [W_SHOWTURTLE] = prim_show, [W_SETPENCOLOR] = prim_setpencolor,
    [W_SETPENSIZE] = prim_setpensize, [W_SETXY] = prim_setxy, [W_SETHEADING] = prim_setheading, [W_FILL] = prim_fill,
    [W_WAIT] = prim_wait, [W_PRINT] = prim_print, [W_REPCOUNT] = prim_repcount, [W_RANDOM] = prim_random,
    [W_SQRT] = prim_sqrt, [W_SIN] = prim_sin, [W_COS] = prim_cos, [W_XCOR] = prim_xcor, [W_YCOR] = prim_ycor,
    [W_HEADING] = prim_heading, [W_SETPENRGB] = prim_setpenrgb,
};

static int step_prim(struct logo_machine *m, const struct logo_step *s) {
    step_fn prim = s->arg > W_NONE && s->arg < W_COUNT ? prims[s->arg] : NULL;
    return prim != NULL ? prim(m, s) : fail(m, LOGO_E_UNKNOWN_WORD, s, NULL);
}

static const step_fn steps_of[OP_COUNT] = {
    [OP_HALT] = step_halt, [OP_NUMBER] = step_number, [OP_WORD] = step_text, [OP_LIST] = step_text,
    [OP_GLOBAL] = step_global, [OP_LOCAL] = step_local, [OP_SET_GLOBAL] = step_set_global,
    [OP_SET_LOCAL] = step_set_local, [OP_ADD] = step_two, [OP_SUB] = step_two, [OP_MUL] = step_two,
    [OP_DIV] = step_two, [OP_MOD] = step_two, [OP_LESS] = step_two, [OP_GREATER] = step_two,
    [OP_LESS_EQUAL] = step_two, [OP_GREATER_EQUAL] = step_two, [OP_EQUAL] = step_equal, [OP_NOT_EQUAL] = step_equal,
    [OP_NEG] = step_one, [OP_NOT] = step_one, [OP_TRUTH] = step_one, [OP_TRUNCATE] = step_one,
    [OP_PRIM] = step_prim, [OP_CALL] = step_call, [OP_CALL_VALUE] = step_call, [OP_JUMP] = step_jump,
    [OP_JUMP_FALSE] = step_jump_false, [OP_REPEAT] = step_repeat, [OP_NEXT] = step_next, [OP_RETURN] = step_return,
    [OP_OUTPUT] = step_output, [OP_RESERVE] = step_reserve, [OP_UNLOOP] = step_unloop,
};

void logo_machine_begin(struct logo_machine *m, const struct logo_program *program, struct turtle *turtle, uint32_t seed) {
    memset(m, 0, sizeof *m);
    m->program = program;
    m->turtle = turtle;
    m->seed = seed != 0 ? seed : 0x2545f491u;
}

void logo_start(struct logo_machine *m) {
    m->at = m->values = m->frames = m->loops = m->steps = m->waiting = 0;
    m->error = (struct logo_error){.kind = LOGO_FINE};
}

enum logo_status logo_run(struct logo_machine *m, uint32_t steps, bool watch) {
    for (uint32_t done = 0; done < steps; done++) {
        const struct logo_step *s = &m->program->code[m->at < LOGO_CODE_MAX ? m->at : 0];
        int came;
        if (m->error.kind != LOGO_FINE) {
            return LOGO_FAILED;
        }
        if (m->at >= m->program->steps) {
            return LOGO_DONE;
        }
        if (m->steps++ >= LOGO_STEPS_MAX) {
            return (enum logo_status)fail(m, LOGO_E_TOO_MANY_STEPS, s, NULL);
        }
        m->at++;
        came = s->op < OP_COUNT && steps_of[s->op] != NULL ? steps_of[s->op](m, s) : fail(m, LOGO_E_UNKNOWN_WORD, s, NULL);
        if (came != GO && !(came == LOGO_MOVED && !watch)) {
            return (enum logo_status)came;
        }
    }
    return LOGO_PAUSED;
}
