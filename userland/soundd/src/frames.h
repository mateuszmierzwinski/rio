/* frames — samples in and out of the server's float32 (plan E3.2).
 *
 * Inside the server every sample is a float in [-1, 1]. Programs and devices
 * speak signed 16-bit; these turn one into the other. Out of the server a
 * sample is clamped (a mix of loud streams goes over 1) and rounded to the
 * nearest step. Interleaved, so `count` is frames x channels. */
#ifndef SOUNDD_FRAMES_H
#define SOUNDD_FRAMES_H

#include <stddef.h>
#include <stdint.h>

void frames_from_s16(const int16_t *in, float *out, size_t count);
void frames_to_s16(const float *in, int16_t *out, size_t count);

/* Mono to stereo: each sample twice. `out` holds 2 x frames. */
void frames_mono_to_stereo(const float *in, float *out, size_t frames);

#endif
