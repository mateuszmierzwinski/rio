/* cursor — the pointer's picture (plan E4.3): an arrow, white with a dark
 * edge and a soft shadow, 32 x 32 premultiplied, its tip at (0, 0). */
#ifndef DISPLAYD_CURSOR_H
#define DISPLAYD_CURSOR_H

#include <stdint.h>

/* Where the arrow's tip is in its picture, from the top left: room for the
 * outline round it. The picture is placed this much up and left of the pointer. */
#define CURSOR_TIP 2

const uint32_t *cursor_arrow(void);

/* The picture of a window_pointer shape (the arrow for one there is none
 * of), and where in it the pointer's place is: the arrow's tip, the middle
 * of the text bar, the tip of the hand's finger. */
const uint32_t *cursor_picture(uint32_t shape, int32_t *tip_x, int32_t *tip_y);

#endif
