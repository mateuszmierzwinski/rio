#include "pilot.h"

#include <stddef.h>

#define PX(n) LEAFLEAP_PX(n)
#define NEAR PX(100)     /* the next leaf this near sideways: a small hop gets there */
#define FAR PX(120)      /* further than this, the biggest hop is asked: it is longer in the air */
#define STEER_FULL PX(30) /* in the air it leans fully until this near, then less */
#define EDGE PX(6)       /* this close to its leaf's edge it hops rather than step off */

static int32_t clamp(int32_t value, int32_t low, int32_t high) {
    return value < low ? low : (value > high ? high : value);
}

static int32_t size_of(int32_t value) {
    return value < 0 ? -value : value;
}

/* Whether another step toward the aim would take Kip off the leaf Kip stands on. */
static bool at_the_edge(const struct leafleap *g, int32_t way) {
    const struct leafleap_leaf *own = leafleap_leaf_numbered(g, (uint32_t)g->standing);
    int32_t off = own != NULL ? g->x - own->x : 0;
    return own != NULL && (way < 0 ? off <= -(own->half - EDGE) : off >= own->half - EDGE);
}

struct leafleap_input pilot_choose(struct pilot *p, const struct leafleap *g) {
    struct leafleap_input in = {0};
    const struct leafleap_leaf *aim;
    int32_t way;
    if (g->standing >= 0) {
        p->aim = (uint32_t)g->standing + 1u;
    }
    aim = leafleap_leaf_numbered(g, p->aim);
    if (aim == NULL) {
        return in;
    }
    way = aim->x - g->x;
    in.lean = clamp(way * LEAFLEAP_FULL / STEER_FULL, -LEAFLEAP_FULL, LEAFLEAP_FULL);
    in.jump = g->standing >= 0 && (size_of(way) <= NEAR || at_the_edge(g, way));
    in.spring = size_of(way) > FAR ? LEAFLEAP_FULL : 0;
    return in;
}
