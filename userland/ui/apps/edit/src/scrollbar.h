/* scrollbar — a scroll bar's arithmetic: how long its thumb is and where it
 * stands for a page partly shown, and how far the page is scrolled when the
 * thumb is dragged somewhere. Lengths are pixels along the bar. Pure. */
#ifndef RIO_EDIT_SCROLLBAR_H
#define RIO_EDIT_SCROLLBAR_H

#include <stdint.h>

#define SCROLLBAR_THUMB_MIN 24 /* the shortest thumb: still something to take hold of */

struct scrollbar {
    int32_t track; /* the bar's length */
    int32_t total; /* the page's height */
    int32_t shown; /* how much of it is seen at once */
    int32_t at;    /* how far it is scrolled */
};

/* The furthest the page scrolls (0 when all of it shows), and `at` kept in that range. */
int32_t scrollbar_furthest(const struct scrollbar *s);
int32_t scrollbar_clamp(const struct scrollbar *s, int32_t at);

/* The thumb's length (the whole track when all of the page shows) and where it begins on the track. */
int32_t scrollbar_thumb_length(const struct scrollbar *s);
int32_t scrollbar_thumb_at(const struct scrollbar *s);

/* How far the page is scrolled when the thumb begins at `thumb_at` of the track. */
int32_t scrollbar_scroll_for(const struct scrollbar *s, int32_t thumb_at);

#endif
