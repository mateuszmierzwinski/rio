#include "figures.h"

#include <stdio.h>
#include <string.h>

void figures_frame(struct figures *f, uint64_t operations, int64_t drawing_us) {
    drawing_us = drawing_us > 0 ? drawing_us : 0;
    f->frames++;
    f->operations += operations;
    f->most = operations > f->most ? operations : f->most;
    f->drawing_us += drawing_us;
    f->slowest_us = drawing_us > f->slowest_us ? drawing_us : f->slowest_us;
}

bool figures_due(struct figures *f, int64_t elapsed_us, char *line) {
    f->since_us += elapsed_us > 0 ? elapsed_us : 0;
    if (f->since_us < FIGURES_EVERY_US) {
        return false;
    }
    if (f->frames == 0) {
        snprintf(line, FIGURES_LINE, "no frame drawn");
    } else {
        snprintf(line, FIGURES_LINE, "%u frames a second, %llu operations a frame (most %llu), %lld us a frame drawn (slowest %lld)",
                 (unsigned)((uint64_t)f->frames * FIGURES_EVERY_US / (uint64_t)f->since_us),
                 (unsigned long long)(f->operations / f->frames), (unsigned long long)f->most,
                 (long long)(f->drawing_us / f->frames), (long long)f->slowest_us);
    }
    memset(f, 0, sizeof *f);
    return true;
}
