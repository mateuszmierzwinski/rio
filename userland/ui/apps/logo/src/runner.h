/* runner: a program run from its first step to its last with nobody
 * watching: how the tutor gets the figure of a task's model answer, and how
 * the tests draw. It uses a program and a machine of its own, so what the
 * child is running is not disturbed. The run is bounded as every run is
 * (machine.h); a `wait` in the program is not waited for. */
#ifndef RIO_LOGO_RUNNER_H
#define RIO_LOGO_RUNNER_H

#include <stdbool.h>

#include "machine.h"
#include "program.h"
#include "turtle.h"

/* `text` compiled in `style` and run with `turtle`. False with `*e` saying
 * why when it did not compile or did not run to its end. What it printed is
 * dropped. */
bool runner_draw(enum logo_style style, const char *text, struct turtle *turtle, struct logo_error *e);

/* The program `runner_draw` last compiled: what the check may ask of it. */
const struct logo_program *runner_program(void);

#endif
