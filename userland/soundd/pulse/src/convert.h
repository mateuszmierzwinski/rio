/* convert — a program's samples as soundd's streams take them (plan E3.4):
 * signed 16-bit, one or two channels (the first two of more). Pure. */
#ifndef RIO_PULSE_CONVERT_H
#define RIO_PULSE_CONVERT_H

#include <stddef.h>
#include <stdint.h>

#include <pulse/sample.h>

/* One channel's sample at `in` (in format f) as signed 16-bit. */
int16_t convert_sample(pa_sample_format_t f, const uint8_t *in);

/* `frames` whole frames of `spec` at `in` into `out`, `out_channels` (1 or 2)
 * samples a frame: the first channels of each frame, converted. */
void convert_frames(const pa_sample_spec *spec, const uint8_t *in, size_t frames, int16_t *out,
                    uint32_t out_channels);

#endif
