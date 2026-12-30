/* taskcheck: whether what the turtle drew is the picture a task asked for.
 *
 * **The drawing is judged, not the program.** The child's lines are tidied
 * (figure.h) and laid over the task's figure: moved so both middles meet,
 * and where the task allows it turned, flipped and scaled, in every way
 * that could fit. The picture is right when no ink of either lies farther
 * from the other than a small tolerance. So it does not matter where the
 * turtle began, which way it faced, in what order the lines came, whether a
 * side was drawn in pieces or twice, or (within the task's limits) how big
 * the picture is. A circle is judged by its roundness instead, and the
 * last task by how much was drawn.
 *
 * A task may also ask for something the program must be made with (a loop,
 * a word of the child's own); that is looked up in the compiled program,
 * whichever style wrote it.
 *
 * When the picture is not right the verdict says in what way, so that the
 * tutor can give a hint that helps. Pure. */
#ifndef RIO_LOGO_TASKCHECK_H
#define RIO_LOGO_TASKCHECK_H

#include <stdbool.h>
#include <stdint.h>

#include "figure.h"
#include "program.h"
#include "turtle.h"

enum check_measure {
    MEASURE_FIGURE, /* the same picture as the task's figure */
    MEASURE_CIRCLE, /* round and closed; `smallest` and `largest` are its radius in steps */
    MEASURE_LINES,  /* at least `smallest` lines, of any shape */
};

/* What a task may ask of the program. */
enum check_need {
    NEED_LOOP = 1u << 0,      /* repeat, for or while */
    NEED_OWN_WORD = 1u << 1,  /* a word or function of the child's own, used */
    NEED_INPUT = 1u << 2,     /* ... that takes an input */
    NEED_RECURSION = 1u << 3, /* ... that calls itself */
    NEED_VALUE = 1u << 4,     /* a value kept under a name */
    NEED_WHILE = 1u << 5,     /* a loop that runs while something is true */
};

struct check_spec {
    uint8_t measure;         /* an enum check_measure */
    bool turn, flip;         /* the picture may be turned; may be a mirror image */
    float smallest, largest; /* MEASURE_FIGURE: the picture's size as a share of the task's figure (0.5: half) */
    uint32_t needs;          /* enum check_need bits */
    const char *named;       /* the name the child's own word must have, or NULL for any */
    uint8_t colours;         /* at least so many pen colours in the picture; 0: any */
    bool own;                /* MEASURE_LINES: the picture must not be the task's figure again (the example, redrawn) */
};

enum check_verdict {
    CHECK_RIGHT,
    CHECK_EMPTY,          /* nothing was drawn */
    CHECK_TOO_MUCH,       /* more lines than can be judged */
    CHECK_TOO_SMALL,      /* the right picture, too small */
    CHECK_TOO_BIG,
    CHECK_OPEN,           /* a line's end meets nothing where the figure is closed */
    CHECK_TOO_FEW_LINES,  /* `have` lines, `want` asked */
    CHECK_TOO_MANY_LINES,
    CHECK_WRONG_SHAPE,    /* the right number of lines, the wrong picture */
    CHECK_NOT_ROUND,
    CHECK_NEEDS_LOOP,     /* the picture is right; the program lacks what the task asks for */
    CHECK_NEEDS_OWN_WORD,
    CHECK_NEEDS_NAMED,
    CHECK_NEEDS_INPUT,
    CHECK_NEEDS_RECURSION,
    CHECK_NEEDS_VALUE,
    CHECK_NEEDS_WHILE,
    CHECK_NEEDS_COLOURS,
    CHECK_NOT_YOUR_OWN,   /* the example's picture again, where the task asks for the child's own */
    CHECK_VERDICTS
};

struct check_result {
    enum check_verdict verdict;
    uint32_t have, want; /* lines or colours, where the verdict counts them */
};

/* The verdict on `n` things the turtle drew. `target` is the task's figure
 * (not looked at for the other measures), `program` what was last run
 * (NULL: nothing, so every need is unmet). */
struct check_result check_drawing(const struct check_spec *spec, const struct figure *target,
                                  const struct turtle_segment *drawn, uint32_t n, const struct logo_program *program);

/* How many different pen colours the lines have. */
uint32_t check_colours(const struct turtle_segment *drawn, uint32_t n);

#endif
