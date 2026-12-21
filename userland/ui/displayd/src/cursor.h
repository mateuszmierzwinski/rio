/* cursor — the pointer's picture (plan E4.3): an arrow, white with a dark
 * edge and a soft shadow, 32 x 32 premultiplied, its tip at (0, 0). */
#ifndef DISPLAYD_CURSOR_H
#define DISPLAYD_CURSOR_H

#include <stdint.h>

const uint32_t *cursor_arrow(void);

#endif
