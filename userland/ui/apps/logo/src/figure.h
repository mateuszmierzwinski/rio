/* figure: a drawing as geometry, for telling whether two drawings are the
 * same picture whatever way each was drawn. A figure is a set of straight
 * lines. Made from the turtle's list it is tidied first: a line of no
 * length is dropped, and lines that lie along one another and touch or
 * overlap become one line, so a side drawn in two pieces, or drawn twice,
 * or walked forth and back, is one side.
 *
 * Two figures are compared by how far the ink of one lies from the ink of
 * the other (`figure_apart`), after one was moved, turned, flipped or
 * scaled onto the other (`figure_place`). A curve is many short lines and
 * is measured the same way; a circle has its own measure (`figure_round`).
 *
 * Bounded: FIGURE_LINES_MAX lines; more are not taken and `cut` says so.
 * No memory is asked for. Pure. */
#ifndef RIO_LOGO_FIGURE_H
#define RIO_LOGO_FIGURE_H

#include <stdbool.h>
#include <stdint.h>

#include "turtle.h"

#define FIGURE_LINES_MAX 4096u

struct figure_line {
    float x1, y1, x2, y2;
};

struct figure {
    struct figure_line line[FIGURE_LINES_MAX];
    uint32_t lines;
    bool cut; /* there were more lines than room */
};

/* Where a figure's ink is and how far it spreads. */
struct figure_size {
    double x, y;   /* the middle of its ink */
    double spread; /* the ink's distance from that middle, as a root of the mean square: its size */
    double length; /* of all its lines */
};

/* How round a figure is. */
struct figure_round {
    double x, y, radius;  /* the circle its ink lies nearest to */
    double unevenness;    /* how far the ink strays from that circle, as a share of the radius */
    uint32_t covered;     /* of FIGURE_SECTORS equal sectors around the middle, how many hold ink */
};

#define FIGURE_SECTORS 36u

/* How a figure is put onto another: moved by (-x, -y), then flipped left to right, turned and scaled about the middle. */
struct figure_placing {
    double x, y;
    double turn; /* degrees, clockwise */
    double scale;
    bool flip;
};

/* The lines the turtle drew (pourings of colour are no lines), tidied. */
void figure_from(struct figure *f, const struct turtle_segment *drawn, uint32_t n);

/* Lines along one another made one, lines of no length dropped. */
void figure_tidy(struct figure *f);

/* The figure's middle and size. False, all zeros, for a figure with no ink. */
bool figure_measure(const struct figure *f, struct figure_size *size);

/* `from` placed into `to` (which may not be `from`). */
void figure_place(const struct figure *from, const struct figure_placing *placing, struct figure *to);

/* How far the point is from the figure's nearest ink; a very large number for an empty figure. */
double figure_distance(const struct figure *f, double x, double y);

/* The farthest any ink of `a` lies from the ink of `b`: 0 when all of `a` is on `b`. */
double figure_apart(const struct figure *a, const struct figure *b);

/* How many line ends touch no other line (within `reach`): 0 for a closed figure, 2 for an open path. */
uint32_t figure_loose_ends(const struct figure *f, double reach);

/* The circle measure. False for a figure with no ink. */
bool figure_roundness(const struct figure *f, struct figure_round *round);

#endif
