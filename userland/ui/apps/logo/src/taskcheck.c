#include "taskcheck.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define TURNS_MAX 96u       /* lines of the task's figure a turn is tried against */
#define ROUND_ENOUGH 0.02   /* a circle's ink may stray this share of its radius */
#define COLOURS_SEEN 32u

static struct figure child, placed, model;

/* How far ink may lie from ink and still be the same picture: a twentieth of the figure's size, at least two steps. */
static double tolerance(const struct figure_size *size) {
    return fmax(2.0, size->spread * 0.05);
}

/* How far apart the child's figure, placed this way, and the model are: the worse of both directions. */
static double apart_when(const struct figure_placing *placing) {
    figure_place(&child, placing, &placed);
    return fmax(figure_apart(&placed, &model), figure_apart(&model, &placed));
}

/* The direction a line runs in, in degrees clockwise from up. */
static double direction(const struct figure_line *l) {
    return atan2((double)l->x2 - l->x1, (double)l->y2 - l->y1) * 180.0 / 3.14159265358979323846;
}

static const struct figure_line *longest(const struct figure *f) {
    const struct figure_line *best = &f->line[0];
    for (uint32_t i = 1; i < f->lines; i++) {
        double a = hypot(f->line[i].x2 - f->line[i].x1, f->line[i].y2 - f->line[i].y1);
        double b = hypot(best->x2 - best->x1, best->y2 - best->y1);
        best = a > b ? &f->line[i] : best;
    }
    return best;
}

/* The best fit over every turn that lays the child's longest line along a line of the model, either way round. */
static double best_turned(struct figure_placing placing) {
    double best = apart_when(&placing), from;
    figure_place(&child, &placing, &placed);
    from = direction(longest(&placed));
    for (uint32_t i = 0; i < model.lines && i < TURNS_MAX; i++) {
        for (int way = 0; way < 2; way++) {
            placing.turn = direction(&model.line[i]) + way * 180.0 - from;
            best = fmin(best, apart_when(&placing));
        }
    }
    return best;
}

/* The best fit of the child's figure onto the model in every way the task allows. */
static double best_fit(const struct check_spec *spec, const struct figure_size *of_child, double scale) {
    struct figure_placing placing = {.x = of_child->x, .y = of_child->y, .scale = scale};
    double best = spec->turn ? best_turned(placing) : apart_when(&placing);
    if (spec->flip) {
        placing.flip = true;
        best = fmin(best, spec->turn ? best_turned(placing) : apart_when(&placing));
    }
    return best;
}

/* Why a figure that does not fit does not: open, too few or too many lines, or simply another shape. */
static struct check_result why_not(void) {
    struct check_result r = {.verdict = CHECK_WRONG_SHAPE, .have = child.lines, .want = model.lines};
    if (figure_loose_ends(&model, 2.0) == 0 && figure_loose_ends(&child, 2.0) > 0) {
        r.verdict = CHECK_OPEN;
    } else if (child.lines < model.lines) {
        r.verdict = CHECK_TOO_FEW_LINES;
    } else if (child.lines > model.lines) {
        r.verdict = CHECK_TOO_MANY_LINES;
    }
    return r;
}

/* The child's figure against the task's: the model is the task's figure with its middle at (0, 0). */
static struct check_result judge_figure(const struct check_spec *spec, const struct figure *target) {
    struct figure_size of_child, of_target;
    double ratio, fit;
    if (!figure_measure(target, &of_target) || !figure_measure(&child, &of_child) || of_child.spread <= 0.0) {
        return (struct check_result){.verdict = CHECK_WRONG_SHAPE};
    }
    figure_place(target, &(struct figure_placing){.x = of_target.x, .y = of_target.y, .scale = 1.0}, &model);
    ratio = of_child.spread / of_target.spread;
    fit = best_fit(spec, &of_child, 1.0 / ratio);
    if (fit > tolerance(&of_target)) {
        return why_not();
    }
    if (ratio < spec->smallest * 0.97 || ratio > spec->largest * 1.03) {
        return (struct check_result){.verdict = ratio < spec->smallest ? CHECK_TOO_SMALL : CHECK_TOO_BIG};
    }
    return (struct check_result){.verdict = CHECK_RIGHT};
}

static struct check_result judge_circle(const struct check_spec *spec) {
    struct figure_round round;
    if (!figure_roundness(&child, &round)) {
        return (struct check_result){.verdict = CHECK_EMPTY};
    }
    if (round.covered < FIGURE_SECTORS) {
        return (struct check_result){.verdict = CHECK_OPEN};
    }
    if (round.unevenness > ROUND_ENOUGH) {
        return (struct check_result){.verdict = CHECK_NOT_ROUND};
    }
    if (round.radius < spec->smallest || round.radius > spec->largest) {
        return (struct check_result){.verdict = round.radius < spec->smallest ? CHECK_TOO_SMALL : CHECK_TOO_BIG};
    }
    return (struct check_result){.verdict = CHECK_RIGHT};
}

/* Enough lines of any shape; where the task asks for a picture of the child's own, not the example's again. */
static struct check_result judge_lines(const struct check_spec *spec, const struct figure *target) {
    static const struct check_spec same = {.measure = MEASURE_FIGURE, .smallest = 0.0f, .largest = 1e9f};
    struct check_result r = {.verdict = CHECK_RIGHT, .have = child.lines, .want = (uint32_t)spec->smallest};
    if (r.have < r.want) {
        r.verdict = CHECK_TOO_FEW_LINES;
    } else if (spec->own && target != NULL && judge_figure(&same, target).verdict == CHECK_RIGHT) {
        r.verdict = CHECK_NOT_YOUR_OWN;
    }
    return r;
}

uint32_t check_colours(const struct turtle_segment *drawn, uint32_t n) {
    uint32_t seen[COLOURS_SEEN], count = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = 0;
        while (k < count && seen[k] != drawn[i].colour) {
            k++;
        }
        if (k == count && count < COLOURS_SEEN && drawn[i].mark == MARK_LINE) {
            seen[count++] = drawn[i].colour;
        }
    }
    return count;
}

/* What the program is made with, as the needs it meets. */
static uint32_t needs_met(const struct logo_program *p, const char *named, bool *has_named) {
    uint32_t met = 0;
    *has_named = named == NULL;
    if (p == NULL) {
        return 0;
    }
    met |= (p->facts & FACT_LOOP) != 0 ? NEED_LOOP : 0u;
    met |= (p->facts & FACT_VALUE) != 0 ? NEED_VALUE : 0u;
    met |= (p->facts & FACT_WHILE) != 0 ? NEED_WHILE : 0u;
    for (uint32_t i = 0; i < p->procs; i++) {
        const struct logo_proc *proc = &p->proc[i];
        if (proc->called && proc->entry >= 0) {
            met |= NEED_OWN_WORD | (proc->params > 0 ? NEED_INPUT : 0u) | (proc->calls_itself ? NEED_RECURSION : 0u);
            *has_named = *has_named || words_same(proc->name, strlen(proc->name), named) != 0;
        }
    }
    return met;
}

/* The first thing the task asks of the program that the program lacks; CHECK_RIGHT when it lacks nothing. */
static enum check_verdict first_unmet(const struct check_spec *spec, const struct logo_program *program) {
    static const enum check_verdict verdict_of[] = {CHECK_NEEDS_LOOP, CHECK_NEEDS_OWN_WORD, CHECK_NEEDS_INPUT,
                                                    CHECK_NEEDS_RECURSION, CHECK_NEEDS_VALUE, CHECK_NEEDS_WHILE};
    bool has_named;
    uint32_t unmet = spec->needs & ~needs_met(program, spec->named, &has_named);
    if ((spec->needs & NEED_OWN_WORD) != 0 && (unmet & NEED_OWN_WORD) == 0 && !has_named) {
        return CHECK_NEEDS_NAMED;
    }
    for (uint32_t bit = 0; bit < 6u; bit++) {
        if ((unmet >> bit & 1u) != 0) {
            return verdict_of[bit];
        }
    }
    return CHECK_RIGHT;
}

/* The picture by the task's measure. */
static struct check_result judge_picture(const struct check_spec *spec, const struct figure *target) {
    if (child.cut) {
        return (struct check_result){.verdict = CHECK_TOO_MUCH};
    }
    if (child.lines == 0) {
        return (struct check_result){.verdict = CHECK_EMPTY};
    }
    if (spec->measure == MEASURE_CIRCLE) {
        return judge_circle(spec);
    }
    return spec->measure == MEASURE_LINES ? judge_lines(spec, target) : judge_figure(spec, target);
}

struct check_result check_drawing(const struct check_spec *spec, const struct figure *target,
                                  const struct turtle_segment *drawn, uint32_t n, const struct logo_program *program) {
    struct check_result r;
    figure_from(&child, drawn, n);
    r = judge_picture(spec, target);
    if (r.verdict != CHECK_RIGHT) {
        return r;
    }
    r.have = check_colours(drawn, n), r.want = spec->colours;
    if (r.have < r.want) {
        r.verdict = CHECK_NEEDS_COLOURS;
        return r;
    }
    r.verdict = first_unmet(spec, program);
    return r;
}
