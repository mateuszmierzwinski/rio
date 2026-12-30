/* clicks — one click or two on rio-vlc's picture (plan E4.27: "Double click
 * on video should fullscreen it"). A single click plays or pauses, a double
 * click makes the film full screen, and the film must not be seen to pause
 * and play again on the way to full screen. So a press does nothing by
 * itself: it waits. A second press within CLICKS_MS and CLICKS_REACH pixels
 * makes the two a double click; a press that waited CLICKS_MS alone was a
 * single click, and is acted on then. Pure: the caller says the time. */
#ifndef RIO_VLC_CLICKS_H
#define RIO_VLC_CLICKS_H

#include <stdbool.h>
#include <stdint.h>

#define CLICKS_MS 400   /* the longest time between a double click's two presses */
#define CLICKS_REACH 6  /* and the farthest apart they may be, each way */

struct clicks {
    bool waiting;  /* a press that may yet become a double click */
    int64_t at_ms; /* when it was */
    int32_t x, y;  /* and where */
};

enum clicks_said {
    CLICKS_WAITS,            /* a first press: nothing to do yet */
    CLICKS_DOUBLE,           /* the second press of a double click: nothing waits any more */
    CLICKS_SINGLE_THEN_WAITS /* the press before was a single click by itself (too long ago or too far): do it; this one waits */
};

/* A press at (x, y) at `now_ms`. */
enum clicks_said clicks_press(struct clicks *c, int64_t now_ms, int32_t x, int32_t y);

/* True once, when a press has waited CLICKS_MS with no second: it was a single click. */
bool clicks_single_due(struct clicks *c, int64_t now_ms);

#endif
