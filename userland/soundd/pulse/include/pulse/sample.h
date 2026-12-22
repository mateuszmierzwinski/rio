/* RIO's libpulse (plan E3.4): sample specifications.
 *
 * Written for RIO from PulseAudio's documented API (a clean-room interface,
 * Matt's decision of 2026-12-21): the names, numbers and layouts are the
 * public ABI's, so a program built against PulseAudio's headers links to this
 * library unchanged; nothing here is PulseAudio's code or text. MIT. */
#ifndef RIO_PULSE_SAMPLE_H
#define RIO_PULSE_SAMPLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PA_CHANNELS_MAX 32U
#define PA_RATE_MAX (48000U * 8U)

typedef enum pa_sample_format {
    PA_SAMPLE_U8 = 0,
    PA_SAMPLE_ALAW = 1,
    PA_SAMPLE_ULAW = 2,
    PA_SAMPLE_S16LE = 3,
    PA_SAMPLE_S16BE = 4,
    PA_SAMPLE_FLOAT32LE = 5,
    PA_SAMPLE_FLOAT32BE = 6,
    PA_SAMPLE_S32LE = 7,
    PA_SAMPLE_S32BE = 8,
    PA_SAMPLE_S24LE = 9,
    PA_SAMPLE_S24BE = 10,
    PA_SAMPLE_S24_32LE = 11,
    PA_SAMPLE_S24_32BE = 12,
    PA_SAMPLE_MAX = 13,
    PA_SAMPLE_INVALID = -1
} pa_sample_format_t;

#define PA_SAMPLE_S16NE PA_SAMPLE_S16LE
#define PA_SAMPLE_FLOAT32NE PA_SAMPLE_FLOAT32LE
#define PA_SAMPLE_S32NE PA_SAMPLE_S32LE

typedef struct pa_sample_spec {
    pa_sample_format_t format;
    uint32_t rate;
    uint8_t channels;
} pa_sample_spec;

typedef uint64_t pa_usec_t;

/* Bytes one sample of the format takes; 0 for an invalid format. */
size_t pa_sample_size_of_format(pa_sample_format_t f);
size_t pa_sample_size(const pa_sample_spec *spec);
size_t pa_frame_size(const pa_sample_spec *spec);
int pa_sample_spec_valid(const pa_sample_spec *spec);
pa_usec_t pa_bytes_to_usec(uint64_t length, const pa_sample_spec *spec);
size_t pa_usec_to_bytes(pa_usec_t t, const pa_sample_spec *spec);

#ifdef __cplusplus
}
#endif

#endif
