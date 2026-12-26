#include "cursor.h"

#include "effects.h"
#include "screen.h"
#include "window_proto.h"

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

#define EDGE 0xff1a1d26u

/* A shape's pieces: rectangles with rounded corners, x, y, w, h, radius. */
struct piece {
    int32_t x, y, w, h, r;
};

/* The bar for text: a stem with a foot at each end. */
static const struct piece text_bar[] = {{7, 3, 2, 19, 0}, {4, 3, 8, 2, 0}, {4, 20, 8, 2, 0}};
/* The hand for a link: a finger up, the palm, a thumb. */
static const struct piece hand[] = {{9, 2, 4, 13, 2}, {6, 10, 13, 12, 3}, {3, 12, 6, 6, 2}};

static void pieces(struct canvas *c, const struct piece *p, uint32_t n, int32_t grow, canvas_color color) {
    for (uint32_t i = 0; i < n; i++) {
        canvas_round_rect(c, (struct canvas_rect){p[i].x - grow, p[i].y - grow, p[i].w + 2 * grow, p[i].h + 2 * grow},
                          p[i].r + grow, color);
    }
}

/* White on a dark edge a pixel wide, as the arrow is. */
static const uint32_t *made_of(uint32_t *into, const struct piece *p, uint32_t n) {
    struct canvas c = {into, SIDE, SIDE, SIDE};
    if (into[SIDE * 12 + 8] == 0) {
        pieces(&c, p, n, 1, EDGE);
        pieces(&c, p, n, 0, 0xffffffffu);
    }
    return into;
}

const uint32_t *cursor_picture(uint32_t shape, int32_t *tip_x, int32_t *tip_y) {
    static uint32_t text_picture[SIDE * SIDE], link_picture[SIDE * SIDE];
    if (shape == POINTER_TEXT) {
        *tip_x = 8, *tip_y = 12;
        return made_of(text_picture, text_bar, 3);
    }
    if (shape == POINTER_LINK) {
        *tip_x = 11, *tip_y = 2;
        return made_of(link_picture, hand, 3);
    }
    *tip_x = CURSOR_TIP, *tip_y = CURSOR_TIP;
    return cursor_arrow();
}
