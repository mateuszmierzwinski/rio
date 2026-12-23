#include "cursor.h"

#include "effects.h"
#include "screen.h"

#define SIDE SCREEN_CURSOR_SIDE

static uint32_t picture[SIDE * SIDE], shade[SIDE * SIDE];

/* The arrow as three triangles, its tip at (0, 0): the head, and a slanted
 * tail of two. Corners at fractions of a pixel: canvas_triangle smooths the
 * edges, where whole-pixel rows gave them a staircase (Matt, 2026-12-23). */
static const float shape[3][6] = {
    {0.0f, 0.0f, 0.0f, 16.5f, 11.8f, 11.8f},   /* the head */
    {3.2f, 12.6f, 6.4f, 11.4f, 10.0f, 19.2f},  /* the tail's upper half */
    {3.2f, 12.6f, 10.0f, 19.2f, 7.0f, 20.4f},  /* and its lower */
};

/* The arrow with its tip at (ox, oy), in one opaque colour. */
static void arrow(struct canvas *c, float ox, float oy, canvas_color color) {
    for (uint32_t t = 0; t < 3u; t++) {
        float xy[6];
        for (uint32_t i = 0; i < 6u; i++) {
            xy[i] = shape[t][i] + (i % 2u == 0u ? ox : oy);
        }
        canvas_triangle(c, xy, color);
    }
}

/* The dark outline: the arrow drawn round the tip's place, a pixel each way. */
static void outline(struct canvas *c, float ox, float oy) {
    for (int32_t dy = -1; dy <= 1; dy++) {
        for (int32_t dx = -1; dx <= 1; dx++) {
            arrow(c, ox + (float)dx, oy + (float)dy, 0xff1a1d26u);
        }
    }
}

const uint32_t *cursor_arrow(void) {
    struct canvas c = {picture, SIDE, SIDE, SIDE}, s = {shade, SIDE, SIDE, SIDE};
    if (picture[SIDE + 1] != 0) {
        return picture; /* made once */
    }
    arrow(&s, 4.0f, 5.0f, 0xff000000u); /* a soft shadow, down and right */
    (void)canvas_blur(&s, (struct canvas_rect){0, 0, SIDE, SIDE}, 2, 2);
    canvas_draw(&c, 0, 0, &s, (struct canvas_rect){0, 0, SIDE, SIDE}, 70);
    outline(&c, (float)CURSOR_TIP, (float)CURSOR_TIP);
    arrow(&c, (float)CURSOR_TIP, (float)CURSOR_TIP, 0xffffffffu);
    return picture;
}
