/* figures: what the game costs, said once a second when it is started with
 * -figures: frames a second, the time a frame's drawing took (the mean and
 * the slowest), and the camera's side: pictures a second and what the kit
 * spent on one. For measuring on the board, where the game has to hold its
 * frame rate with the camera on.
 *
 * Pure: it is told every frame and the time that passed, and gives a line. */
#ifndef RIO_GAMES_LEAFLEAP_FIGURES_H
#define RIO_GAMES_LEAFLEAP_FIGURES_H

#include <stdbool.h>
#include <stdint.h>

#define FIGURES_EVERY_US 1000000 /* a line a second */
#define FIGURES_LINE 160u        /* room for a line */

struct figures {
    uint32_t frames;
    int64_t drawing_us, slowest_us;
    int64_t since_us; /* time gathered since the last line */
};

/* The camera's side of a line, as the kit's reader says it. */
struct figures_camera {
    bool on;
    uint32_t pictures_a_second;
    uint32_t cost_us; /* the kit's time for one picture */
};

/* A frame was drawn in `drawing_us` microseconds. */
void figures_frame(struct figures *f, int64_t drawing_us);

/* `elapsed_us` more passed. True, with the line of the second gone by in
 * `line` (FIGURES_LINE bytes) and the count begun anew, when a second is
 * full; time that ran backwards counts as none. A second with no frame says
 * so, and divides by nothing. */
bool figures_due(struct figures *f, int64_t elapsed_us, const struct figures_camera *camera, char *line);

#endif
