#include "runner.h"

static struct logo_program program;
static struct logo_machine machine;

const struct logo_program *runner_program(void) {
    return &program;
}

bool runner_draw(enum logo_style style, const char *text, struct turtle *turtle, struct logo_error *e) {
    enum logo_status status = LOGO_PAUSED;
    logo_program_reset(&program);
    if (!logo_compile_as(style, &program, NULL, text, e)) {
        return false;
    }
    logo_machine_begin(&machine, &program, turtle, 1u);
    logo_start(&machine);
    while (status != LOGO_DONE && status != LOGO_FAILED) {
        status = logo_run(&machine, 100000u, false);
        machine.out_n = 0;
    }
    if (status == LOGO_FAILED) {
        *e = machine.error;
        e->style = style;
    }
    return status == LOGO_DONE;
}
