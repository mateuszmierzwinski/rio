/* before: the field as Risky Birds drew it before it had a world: one fill,
 * the water's three bands, and a triangle or two for each thing. Kept in the
 * tests only, to say what a frame cost then against what it costs now. */
#ifndef RIO_GAMES_RISKYBIRDS_TEST_BEFORE_H
#define RIO_GAMES_RISKYBIRDS_TEST_BEFORE_H

#include <stdint.h>

#include "canvas.h"
#include "riskybirds.h"

/* The old picture of a flight into `field`; the drawing operations it took. */
uint32_t before_paint(struct canvas *field, const struct riskybirds *run);

#endif
