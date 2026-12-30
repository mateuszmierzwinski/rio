/* ran: for the tests, a program compiled and run to its end with what it
 * printed kept, its turtle and its mistake at hand. */
#ifndef RIO_LOGO_TEST_RAN_H
#define RIO_LOGO_TEST_RAN_H

#include <math.h>
#include <string.h>

#include "machine.h"
#include "program.h"
#include "turtle.h"

static struct logo_program ran_program;
static struct logo_machine ran_machine;
static struct turtle ran_turtle;
static struct turtle_segment ran_segments[TURTLE_SEGMENTS_MAX];
static char ran_printed[8192];
static struct logo_error ran_error;

/* The machine run until it ends, what it prints gathered. The mistake it ended with, or LOGO_FINE. */
__attribute__((unused)) static enum logo_error_kind ran_to_the_end(void) {
    enum logo_status status = LOGO_PAUSED;
    logo_start(&ran_machine);
    while (status != LOGO_DONE && status != LOGO_FAILED) {
        status = logo_run(&ran_machine, 50000u, false);
        if (strlen(ran_printed) + ran_machine.out_n < sizeof ran_printed) {
            memcpy(ran_printed + strlen(ran_printed), ran_machine.out, ran_machine.out_n + 1u);
        }
        ran_machine.out_n = 0, ran_machine.out[0] = '\0';
    }
    ran_error = ran_machine.error;
    return status == LOGO_FAILED ? ran_error.kind : LOGO_FINE;
}

/* A line run after what ran before: the turtle, the values and (from `library`) the taught words stay. */
__attribute__((unused)) static enum logo_error_kind ran_more(enum logo_style style, const char *library, const char *text) {
    ran_printed[0] = '\0';
    if (!logo_compile_as(style, &ran_program, library, text, &ran_error)) {
        return ran_error.kind;
    }
    return ran_to_the_end();
}

/* A program run from nothing: a new turtle, no values, no taught words. */
__attribute__((unused)) static enum logo_error_kind ran(enum logo_style style, const char *text) {
    logo_program_reset(&ran_program);
    turtle_begin(&ran_turtle, ran_segments, TURTLE_SEGMENTS_MAX);
    logo_machine_begin(&ran_machine, &ran_program, &ran_turtle, 7u);
    return ran_more(style, NULL, text);
}

__attribute__((unused)) static enum logo_error_kind ran_classic(const char *text) {
    return ran(STYLE_CLASSIC, text);
}

__attribute__((unused)) static enum logo_error_kind ran_c(const char *text) {
    return ran(STYLE_C, text);
}

/* Whether the program ran well and printed exactly this. */
__attribute__((unused)) static bool prints(enum logo_style style, const char *text, const char *expected) {
    return ran(style, text) == LOGO_FINE && strcmp(ran_printed, expected) == 0;
}

/* Whether the turtle stands at (x, y), within a hundredth of a step. */
__attribute__((unused)) static bool turtle_at(double x, double y) {
    return fabs(ran_turtle.x - x) < 0.01 && fabs(ran_turtle.y - y) < 0.01;
}

#endif
