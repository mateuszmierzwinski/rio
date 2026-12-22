/* fake_soundd — soundd's side of the streams area, for host tests (plan
 * E3.4): an area in a file, and a thread taking 480 frames a slot every
 * 10 ms, honouring pause and flush as soundd does. */
#ifndef RIO_PULSE_FAKE_SOUNDD_H
#define RIO_PULSE_FAKE_SOUNDD_H

#include <stdbool.h>

#include "streams.h"

/* The area made at `path` and served; NULL if it could not be. */
struct streams_area *fake_soundd_start(const char *path);
/* Stops taking frames (the area stays, its server pid kept or cleared). */
void fake_soundd_stop(bool clear_server);

#endif
