/* fieldview: the drawing field as pixels. What the turtle drew is kept in
 * a picture of the field's size, white with an optional grid; each new
 * line is added to it once, so that showing the field again costs a copy
 * and not a redraw of every line (as Paint keeps its picture). The turtle
 * itself is not in the picture: it is drawn over a copy of it, as a small
 * turtle seen from above whose head shows where it is going.
 *
 * The field's middle is the turtle's (0, 0), a step is a pixel, and y grows
 * upwards in the turtle's world and downwards on the screen. */
#ifndef RIO_LOGO_FIELDVIEW_H
#define RIO_LOGO_FIELDVIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "turtle.h"

#define FIELDVIEW_TURTLE 56 /* the side of the square the turtle's picture fits in */
#define FIELDVIEW_GRID 50   /* steps between the grid's lines */

struct fieldview {
    struct canvas picture; /* the lines, opaque; px from malloc */
    uint32_t drawn;        /* how many of the turtle's segments are in it */
    uint32_t wiped;        /* the turtle's count of wipes it was made at */
    bool grid;
};

/* How the turtle is shown: where, which way, and what its pen is like. */
struct fieldview_pose {
    double x, y, heading;
    uint32_t colour;
    bool pen_down;
    bool hidden; /* hideturtle: nothing of it is drawn */
};

/* A white picture `width` by `height`. False with no memory. */
bool fieldview_begin(struct fieldview *v, int32_t width, int32_t height);
void fieldview_end(struct fieldview *v);

/* The picture white again (with the grid, when it is on), nothing of the turtle's in it. */
void fieldview_clear(struct fieldview *v);

/* The grid shown or not: the picture is made again from all the turtle drew. */
void fieldview_set_grid(struct fieldview *v, bool grid, const struct turtle *t);

/* Whatever the turtle drew since the last call, but at most up to segment
 * `upto`, added to the picture. The part of the picture that changed (no
 * width: none; all of it after a wipe). */
struct canvas_rect fieldview_catch_up(struct fieldview *v, const struct turtle *t, uint32_t upto);

/* A place of the turtle's world as a pixel of the picture. */
void fieldview_pixel(const struct fieldview *v, double x, double y, int32_t *px, int32_t *py);

/* The square of the picture the turtle's own picture lies in when it stands at (x, y). */
struct canvas_rect fieldview_turtle_box(const struct fieldview *v, double x, double y);

/* The turtle drawn over `frame`, a canvas of the picture's size. */
void fieldview_draw_turtle(const struct fieldview *v, struct canvas *frame, const struct fieldview_pose *pose);

/* A line of the turtle's world drawn straight into `frame` (the part of a line the turtle is still walking). */
void fieldview_draw_line(const struct fieldview *v, struct canvas *frame, const struct turtle_segment *line);

/* The smallest rectangle that holds both; one of no width counts for nothing. */
struct canvas_rect fieldview_union(struct canvas_rect a, struct canvas_rect b);

#endif
