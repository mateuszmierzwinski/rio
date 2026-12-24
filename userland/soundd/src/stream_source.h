/* stream_source — one slot of the streams area as an engine source (plan
 * E3.2): the program's s16 frames, at its rate, made float stereo at the
 * device's rate. What the slot says is checked every pull (streams.h): a bad
 * rate, channel count, gain or counter plays silence and changes nothing.
 * A mixer's volumes (the slot's and the area's master) scale its gain. */
#ifndef SOUNDD_STREAM_SOURCE_H
#define SOUNDD_STREAM_SOURCE_H

#include <stdbool.h>

#include "ports.h"
#include "resample.h"
#include "streams.h"

#define STREAM_CHUNK 256u  /* input frames converted at a time */
#define STREAM_CARRY 2048u /* output frames made but not yet asked for */

struct stream_source {
    struct streams_area *area;
    uint32_t slot, device_rate;
    struct resampler rs;
    uint32_t rate, channels; /* what rs was made for; 0: none */
    float in[2u * STREAM_CHUNK];
    float carry[2u * STREAM_CARRY];
    uint32_t carried;
    uint32_t flushes_seen; /* the slot's flush count last honoured */
    uint64_t refused; /* pulls a slot's numbers did not make sense for */
    struct soundd_source source;
    /* Wakes a program waiting on a futex word in the area (a shared futex
     * wake); NULL: nobody is woken (the host tests). */
    void (*wake)(_Atomic uint32_t *word);
};

/* The source for slot `slot` of `area`. */
void stream_source_init(struct stream_source *s, struct streams_area *area, uint32_t slot, uint32_t device_rate,
                        void (*wake)(_Atomic uint32_t *word));
void stream_source_free(struct stream_source *s);

/* Frees the slot of a program that is gone (`alive` says), or that closed it
 * and whose frames are all played. Called between periods. */
void stream_source_tend(struct stream_source *s, bool (*alive)(uint32_t pid));

#endif
