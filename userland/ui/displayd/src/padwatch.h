/* padwatch — game controllers handed to the window in front (plan K10.13).
 *
 * The pad service writes what each pad is doing into the pad area
 * (protocol/pads.h). Each frame the desktop looks at the area's count: a
 * pad that changed, came or went since it was last told is told to the
 * window in front, and a window that comes to the front is told every pad
 * that is there, so it never has to ask. Pure but for the area it reads. */
#ifndef DISPLAYD_PADWATCH_H
#define DISPLAYD_PADWATCH_H

#include <stdbool.h>
#include <stdint.h>

#include "pads.h"

struct padwatch {
    const struct pads_area *area;
    uint32_t changes;            /* the area's count when it was last read */
    uint32_t front;              /* the window last told */
    struct pad told[PADS_MAX];   /* what it was told of each pad */
    bool looked;
};

/* Tells pad `n`, as `p`, to window `front`. */
typedef void (*padwatch_tell)(void *ctx, uint32_t front, uint32_t n, const struct pad *p);

/* One look: `front` is the window in front now (0: none, and nobody is
 * told). How many pads were told. */
uint32_t padwatch_look(struct padwatch *w, uint32_t front, padwatch_tell tell, void *ctx);

#endif
