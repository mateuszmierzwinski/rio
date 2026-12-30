/* machine: carries out a compiled program (program.h), a few steps at a
 * time. It is a machine that can be put down and taken up again: every call
 * to `logo_run` does at most so many steps and comes back, so the window's
 * event loop is never held and the Stop button only has to not call it
 * again. No thread, no signal: a child's endless loop costs one slice.
 *
 * **Bounds a run cannot pass**, each ending it with a message a child can
 * act on: LOGO_STEPS_MAX steps in all; LOGO_FRAMES_MAX words calling words
 * (recursion with no way out); a number that is not one (a division by
 * zero, the root of less than nothing, a sum past what numbers hold); the
 * turtle's list of lines being full. Pure but for the turtle it moves. */
#ifndef RIO_LOGO_MACHINE_H
#define RIO_LOGO_MACHINE_H

#include <stdbool.h>
#include <stdint.h>

#include "program.h"
#include "turtle.h"

#define LOGO_STEPS_MAX 4000000u /* of one run */
#define LOGO_VALUES_MAX 2048u
#define LOGO_FRAMES_MAX 200u
#define LOGO_LOOPS_MAX 256u
#define LOGO_OUT_MAX 1024u      /* bytes printed and not yet taken */
#define LOGO_WAIT_MAX 600.0     /* ticks of one `wait`: ten seconds */
#define LOGO_NUMBER_MAX 1e12    /* a result past this is no number a turtle can use */

enum logo_status {
    LOGO_DONE,    /* the program ended */
    LOGO_PAUSED,  /* the slice's steps were used up, or the printed text must be taken first: call again */
    LOGO_MOVED,   /* the turtle did something to look at: call again */
    LOGO_WAITING, /* `wait`: call again after `waiting` ticks (sixtieths of a second) */
    LOGO_FAILED,  /* stopped by a mistake: `error` says which */
};

enum logo_value_kind { VALUE_NUMBER = 0, VALUE_WORD, VALUE_LIST };

struct logo_value {
    uint8_t kind;
    uint32_t at; /* a word's or list's text in the program's pool */
    double number;
};

struct logo_frame {
    uint32_t back;    /* the step to go on with after the word */
    uint32_t base;    /* where its inputs begin among the values */
    uint32_t loops;   /* how many loops were open when it was called */
    int32_t proc;
    bool wants_value;
};

struct logo_loop {
    uint32_t left, turn;
};

struct logo_machine {
    const struct logo_program *program;
    struct turtle *turtle;
    uint32_t at; /* the step to do next */
    struct logo_value value[LOGO_VALUES_MAX];
    uint32_t values;
    struct logo_frame frame[LOGO_FRAMES_MAX];
    uint32_t frames;
    struct logo_loop loop[LOGO_LOOPS_MAX];
    uint32_t loops;
    struct logo_value kept[LOGO_NAMES_MAX]; /* the values under names, by the program's name numbers */
    bool has[LOGO_NAMES_MAX];
    uint32_t steps;   /* done in this run */
    uint32_t waiting; /* ticks to rest, when LOGO_WAITING */
    uint32_t seed;    /* of `random` */
    struct logo_error error;
    char out[LOGO_OUT_MAX]; /* what `print` wrote, a line end after each; the caller takes it and sets out_n to 0 */
    uint32_t out_n;
};

/* A machine for this program and turtle, with no value kept under any name. */
void logo_machine_begin(struct logo_machine *m, const struct logo_program *program, struct turtle *turtle, uint32_t seed);

/* Ready to run the program from its first step; the values under names stay. */
void logo_start(struct logo_machine *m);

/* At most `steps` steps done. With `watch`, comes back as LOGO_MOVED after
 * each thing the turtle did, so that it can be shown. */
enum logo_status logo_run(struct logo_machine *m, uint32_t steps, bool watch);

#endif
