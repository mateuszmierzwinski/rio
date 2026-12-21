/* ports — what the engine is wired to, as interfaces (plan E3.2). The
 * engine knows nothing of /dev/pcm0 or of shared memory: a device and its
 * sources are given to it, and the tests give it fakes. */
#ifndef SOUNDD_PORTS_H
#define SOUNDD_PORTS_H

#include <stddef.h>
#include <stdint.h>

/* A device: a ring of `periods` periods of `period_frames` stereo s16 frames,
 * played round and round. */
struct soundd_device {
    void *self;
    uint32_t rate, period_frames, periods;
    /* The period at `index` (counted from the start, taken mod periods): where
     * its frames are written. */
    int16_t *(*period)(void *self, uint64_t index);
    int (*start)(void *self);
    /* Blocks until a period more was played: how many have been, in all; -1
     * when the device failed. */
    int64_t (*wait)(void *self);
    void (*stop)(void *self);
};

/* A source: a stream's frames, as float stereo at the device's rate. */
struct soundd_source {
    void *self;
    /* Up to `frames` frames into `out`: how many it had. Fewer is a stream
     * that ran short; the rest of the period is silence for it. */
    size_t (*pull)(void *self, float *out, size_t frames);
    float gain;
};

#endif
