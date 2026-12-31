/* pilot: a player made of rules, for the game started with -auto (a soak
 * test on the board, a climb to watch) and for the rules' own tests: it
 * runs under the next leaf up and hops, steering in the air. It plays well
 * enough to climb, and falls now and then, as players do. Pure. */
#ifndef RIO_GAMES_LEAFLEAP_PILOT_H
#define RIO_GAMES_LEAFLEAP_PILOT_H

#include <stdint.h>

#include "leafleap.h"

struct pilot {
    uint32_t aim; /* the leaf it is hopping to; 0: none yet */
};

/* What the pilot asks of the next step of a climb. */
struct leafleap_input pilot_choose(struct pilot *p, const struct leafleap *g);

#endif
