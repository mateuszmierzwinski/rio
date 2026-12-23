/* cursor — the pointer's picture (plan E4.3): an arrow, white with a dark
 * edge and a soft shadow, 32 x 32 premultiplied, its tip at (0, 0). */
#ifndef DISPLAYD_CURSOR_H
#define DISPLAYD_CURSOR_H

#include <stdint.h>

/* Where the arrow's tip is in its picture, from the top left: room for the
 * outline round it. The picture is placed this much up and left of the pointer. */
#define CURSOR_TIP 2

const uint32_t *cursor_arrow(void);

#endif
