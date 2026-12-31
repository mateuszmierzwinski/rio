#include "figures.h"

#include <stdio.h>
#include <string.h>

void figures_frame(struct figures *f, int64_t drawing_us) {
    drawing_us = drawing_us > 0 ? drawing_us : 0;
    f->frames++;
    f->drawing_us += drawing_us;
    f->slowest_us = drawing_us > f->slowest_us ? drawing_us : f->slowest_us;
}

/* The game's half of the line into `line`: how many bytes it took. */
static int say_the_frames(const struct figures *f, char *line) {
    if (f->frames == 0) {
        return snprintf(line, FIGURES_LINE, "no frame drawn");
    }
    return snprintf(line, FIGURES_LINE, "%u frames a second, %lld us a frame drawn (slowest %lld)",
                    (unsigned)((uint64_t)f->frames * FIGURES_EVERY_US / (uint64_t)f->since_us),
                    (long long)(f->drawing_us / f->frames), (long long)f->slowest_us);
}

bool figures_due(struct figures *f, int64_t elapsed_us, const struct figures_camera *camera, char *line) {
    int said;
    f->since_us += elapsed_us > 0 ? elapsed_us : 0;
    if (f->since_us < FIGURES_EVERY_US) {
        return false;
    }
    said = say_the_frames(f, line);
    if (camera->on) {
        snprintf(line + said, FIGURES_LINE - (size_t)said, "; camera %u pictures a second, %u us a picture", camera->pictures_a_second,
                 camera->cost_us);
    } else {
        snprintf(line + said, FIGURES_LINE - (size_t)said, "; no camera");
    }
    memset(f, 0, sizeof *f);
    return true;
}
