/* zoom — how the image editor's picture is looked at (plan E5.3): the zoom's
 * steps from 12.5% to 1600%, which pixel of the picture is under a point of
 * the window and the other way round, and the picture's drawing into the
 * window over a checkerboard with the selection's outline. Pure.
 *
 * Where the picture stands and how far it may be moved are the picture
 * viewer's (pictures' view.h: struct view, view_drawn, view_clamp,
 * view_pan_by), compiled in as they are. Only its zoom steps are not used:
 * they stop at 25% and 800%, and its view_zoom_to keeps a zoom between
 * those, so the zoom is set here, always as thousandths (never VIEW_ZOOM_FIT). */
#ifndef RIO_IMAGE_ZOOM_H
#define RIO_IMAGE_ZOOM_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "draw.h"
#include "select.h"
#include "view.h"

#define ZOOM_LEAST 125u   /* thousandths: 12.5% */
#define ZOOM_ACTUAL 1000u
#define ZOOM_MOST 16000u  /* 1600% */

/* The step after `zoom` going in (direction above 0) or out: 12.5, 25, 33,
 * 50, 67, 100, 150, 200, 300, 400, 600, 800, 1200, 1600 percent. Past the
 * ends it is the end. */
uint32_t zoom_step(uint32_t zoom, int direction);

/* The largest step, 100% at the most, at which a picture of this size is wholly in the space; the least for one too large. */
uint32_t zoom_fitting(int32_t picture_w, int32_t picture_h, struct canvas_rect space);

/* The zoom set to `zoom` (brought between the least and the most); the
 * place of the picture that was under window point (x, y) stays under it as
 * far as the picture's edges allow. */
void zoom_set(struct view *v, struct canvas_rect space, uint32_t zoom, int32_t x, int32_t y);

/* The picture's pixel under window point (x, y) into *at, which may be
 * outside the picture (a drag goes on past its edge). True when it is in it.
 * False, and *at untouched, for no picture or no space. */
bool zoom_to_picture(const struct view *v, struct canvas_rect space, int32_t x, int32_t y, struct draw_point *at);

/* The part of the space that shows `part` of the picture; no size when none of it is in sight. */
struct canvas_rect zoom_to_window(const struct view *v, struct canvas_rect space, struct canvas_rect part);

/* What is drawn: the view, the space of the window it has, the picture's
 * composite (straight pixels, the picture's size), the selection (NULL: no
 * outline) and the colour around a picture smaller than the space. */
struct zoom_scene {
    struct view view;
    struct canvas_rect space;
    const uint32_t *flat;
    const struct selection *selection;
    canvas_color around;
};

/* The part of the space inside `clip` drawn into the window's canvas: each
 * window pixel takes the nearest picture pixel, over grey and white checks
 * where that is see-through; the selection's edge is a line one window pixel
 * thin, in dashes of black and white. False with no memory, nothing drawn. */
bool zoom_draw(struct canvas *out, const struct zoom_scene *scene, struct canvas_rect clip);

#endif
