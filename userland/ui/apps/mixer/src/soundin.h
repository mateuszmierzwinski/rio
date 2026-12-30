/* soundin — the inputs sound can be recorded from as they are now: the
 * kernel's list and the choice file (soundd's usbin.h) read, as soundapply
 * reads the outputs. The mixer only shows them: an input has no level that
 * could be set, and choosing one is System Settings' (Sound, Input). */
#ifndef RIO_MIXER_SOUNDIN_H
#define RIO_MIXER_SOUNDIN_H

#include <stdint.h>

#include "usbin.h"

/* The inputs there are now into `out` (at most `max`), and which is the
 * chosen one in `*chosen` (0 when there is none); how many. */
uint32_t soundin_list(struct usbin *out, uint32_t max, uint32_t *chosen);

#endif
