/* soundapply — the sound output a person chose, put into effect: written
 * into the sound server's options and the server started again (it is gone
 * for a second, and what plays starts again). System Settings and the Sound
 * Recorder both choose an output; this is the one place that does it. */
#ifndef RIO_SETTINGS_SOUNDAPPLY_H
#define RIO_SETTINGS_SOUNDAPPLY_H

#include <stdbool.h>
#include <stdint.h>

#include "soundout.h"

/* The outputs there are now into `out` (at most `max`), and which is the chosen one in `*chosen`; how many. */
uint32_t soundapply_list(struct soundout *out, uint32_t max, uint32_t *chosen);

/* `o` becomes the output: false when its options could not be written. */
bool soundapply_choose(const struct soundout *o);

#endif
