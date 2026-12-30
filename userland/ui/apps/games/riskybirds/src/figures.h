/* figures: what a frame costs, said once a second when the program is
 * started with -figures: frames a second, drawing operations a frame (the
 * mean and the most), and the time a frame's drawing took. For measuring on
 * the board, where the game has to stay smooth.
 *
 * Pure: it is told every frame and the time that passed, and gives a line. */
#ifndef RIO_GAMES_RISKYBIRDS_FIGURES_H
#define RIO_GAMES_RISKYBIRDS_FIGURES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FIGURES_EVERY_US 1000000 /* a line a second */
#define FIGURES_LINE 128u        /* room for a line */

struct figures {
    uint32_t frames;
    uint64_t operations, most;
    int64_t drawing_us, slowest_us;
    int64_t since_us; /* time gathered since the last line */
};

/* A frame was drawn with `operations` drawing operations in `drawing_us` microseconds. */
void figures_frame(struct figures *f, uint64_t operations, int64_t drawing_us);

/* `elapsed_us` more passed. True, with the line of the second gone by in
 * `line` (FIGURES_LINE bytes) and the count begun anew, when a second is
 * full; time that ran backwards counts as none. A second with no frame
 * says so, and divides by nothing. */
bool figures_due(struct figures *f, int64_t elapsed_us, char *line);

#endif
