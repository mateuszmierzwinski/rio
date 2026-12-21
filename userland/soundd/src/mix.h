/* mix — streams summed into a device's period (plan E3.2). Float, so loud
 * streams add without wrapping; the device's conversion clamps. */
#ifndef SOUNDD_MIX_H
#define SOUNDD_MIX_H

#include <stddef.h>

void mix_clear(float *acc, size_t count);

/* acc += src x gain, `count` samples. */
void mix_add(float *acc, const float *src, size_t count, float gain);

/* The largest magnitude in a buffer: for a meter, and for the tests. */
float mix_peak(const float *buf, size_t count);

#endif
