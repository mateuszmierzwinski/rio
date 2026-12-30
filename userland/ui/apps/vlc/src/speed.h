/* speed — the speeds rio-vlc's Playback menu offers (plan E4.27), slowest
 * first: what each is called and the rate VLC is given for it. Pure. */
#ifndef RIO_VLC_SPEED_H
#define RIO_VLC_SPEED_H

#include <stdint.h>

#define SPEEDS 7u
#define SPEED_NORMAL 3u /* the index of 1x */

/* The rate of speed `index`; 1 for an index that is none. */
float speed_rate(uint32_t index);

/* Its name in the menu ("0.25x"); "" for an index that is none. */
const char *speed_label(uint32_t index);

#endif
