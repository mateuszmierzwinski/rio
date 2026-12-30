/* shapes: the few shapes the tutor and the turtle are drawn with that the
 * canvas has no call for: a filled convex polygon, an ellipse at any turn,
 * a thick line with round ends, an arc, a star. They are for opaque colours.
 *
 * A shape is filled row by row with the canvas's own fills: one fill for the
 * part of a row that is wholly inside, and for each pixel on the shape's rim
 * the colour laid over it by the share of the pixel that is inside (four
 * lines a pixel row, exact along each). So a shape has smooth edges and no
 * seams inside, which triangles laid side by side would have. That is many
 * small fills: the shapes are meant for a picture kept off the screen and
 * copied in (the tutor's portrait, the field's frame), not for a window that
 * is said as a list. */
#ifndef RIO_LOGO_SHAPES_H
#define RIO_LOGO_SHAPES_H

#include <stdint.h>

#include "canvas.h"

#define SHAPES_CORNERS_MAX 48u

struct shape_point {
    float x, y;
};

/* A convex polygon of `n` corners (3 to SHAPES_CORNERS_MAX), filled. */
void shape_polygon(struct canvas *c, const struct shape_point *corner, uint32_t n, canvas_color color);

/* An ellipse with its middle at (x, y) and half-axes rx and ry, turned `turn` degrees clockwise. */
void shape_ellipse(struct canvas *c, float x, float y, float rx, float ry, float turn, canvas_color color);

/* A line `width` thick with round ends. */
void shape_line(struct canvas *c, float x1, float y1, float x2, float y2, float width, canvas_color color);

/* Part of a circle's rim, from angle `from` to `to` (degrees, clockwise from up), drawn `width` thick. */
void shape_arc(struct canvas *c, float x, float y, float radius, float from, float to, float width, canvas_color color);

/* A star of five points with its middle at (x, y), `radius` to its points: five of the canvas's triangles, each
 * from a point to the two dents across from it, which overlap in the middle and so leave no seam. Fit for a window. */
void shape_star(struct canvas *c, float x, float y, float radius, canvas_color color);

/* An opaque colour from 0xRRGGBB. */
canvas_color shape_rgb(uint32_t rgb);

#endif
