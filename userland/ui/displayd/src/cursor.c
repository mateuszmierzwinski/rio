#include "cursor.h"

#include "effects.h"
#include "screen.h"

#define SIDE SCREEN_CURSOR_SIDE
#define LENGTH 20 /* rows of the arrow */

static uint32_t picture[SIDE * SIDE];

/* Row y of the arrow spans x = 0 .. y * 11 / 16 (a 35-degree point), its tip
 * at the top left; the lower part narrows to a tail. */
static int32_t row_width(int32_t y) {
    return y < 15 ? y * 11 / 16 + 1 : 11 - (y - 15) * 2;
}

static void arrow(struct canvas *c, int32_t ox, int32_t oy, canvas_color color, int32_t grow) {
    for (int32_t y = 0; y < LENGTH; y++) {
        int32_t w = row_width(y) + grow;
        if (w > 0) {
            canvas_fill_over(c, (struct canvas_rect){ox - grow / 2, oy + y, w, 1}, color);
        }
    }
}

const uint32_t *cursor_arrow(void) {
    struct canvas c = {picture, SIDE, SIDE, SIDE};
    if (picture[0] != 0 || picture[SIDE] != 0) {
        return picture; /* made once */
    }
    arrow(&c, 3, 3, canvas_rgba(0, 0, 0, 70), 2);
    (void)canvas_blur(&c, (struct canvas_rect){0, 0, SIDE, SIDE}, 1, 2);
    arrow(&c, 1, 1, 0xff1a1d26u, 2);
    arrow(&c, 1, 1, 0xffffffffu, -1);
    return picture;
}
