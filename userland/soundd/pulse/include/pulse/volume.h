/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_VOLUME_H
#define RIO_PULSE_VOLUME_H

#include <stdint.h>

#include <pulse/channelmap.h>
#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t pa_volume_t;

#define PA_VOLUME_NORM ((pa_volume_t)0x10000U)
#define PA_VOLUME_MUTED ((pa_volume_t)0U)
#define PA_VOLUME_MAX ((pa_volume_t)UINT32_MAX / 2)
#define PA_VOLUME_INVALID ((pa_volume_t)UINT32_MAX)
#define PA_VOLUME_IS_VALID(v) ((v) <= PA_VOLUME_MAX)
#define PA_CLAMP_VOLUME(v) ((v) > PA_VOLUME_MAX ? PA_VOLUME_MAX : (v))
#define pa_cvolume_reset(a, n) pa_cvolume_set((a), (n), PA_VOLUME_NORM)
#define pa_cvolume_mute(a, n) pa_cvolume_set((a), (n), PA_VOLUME_MUTED)
#define PA_CVOLUME_SNPRINT_MAX 320

typedef struct pa_cvolume {
    uint8_t channels;
    pa_volume_t values[PA_CHANNELS_MAX];
} pa_cvolume;

int pa_cvolume_equal(const pa_cvolume *a, const pa_cvolume *b);
pa_cvolume *pa_cvolume_init(pa_cvolume *a);
pa_cvolume *pa_cvolume_set(pa_cvolume *a, unsigned channels, pa_volume_t v);
int pa_cvolume_valid(const pa_cvolume *v);
pa_volume_t pa_cvolume_avg(const pa_cvolume *a);
pa_volume_t pa_cvolume_max(const pa_cvolume *a);
pa_volume_t pa_cvolume_min(const pa_cvolume *a);
int pa_cvolume_channels_equal_to(const pa_cvolume *a, pa_volume_t v);
float pa_cvolume_get_balance(const pa_cvolume *v, const pa_channel_map *map);
/* Left and right scaled so the louder keeps the loudest of them, the other set by balance -1..1. */
pa_cvolume *pa_cvolume_set_balance(pa_cvolume *v, const pa_channel_map *map, float new_balance);
pa_cvolume *pa_cvolume_scale(pa_cvolume *v, pa_volume_t max);
/* PulseAudio's software scale is cubic: linear amplitude = (v / NORM)^3. */
pa_volume_t pa_sw_volume_from_linear(double v);
double pa_sw_volume_to_linear(pa_volume_t v);
pa_volume_t pa_sw_volume_multiply(pa_volume_t a, pa_volume_t b);
/* Every channel of `a` multiplied by `b`, into `dest` (which may be `a`). */
pa_cvolume *pa_sw_cvolume_multiply_scalar(pa_cvolume *dest, const pa_cvolume *a, pa_volume_t b);
pa_volume_t pa_sw_volume_from_dB(double f);
double pa_sw_volume_to_dB(pa_volume_t v);
char *pa_cvolume_snprint(char *s, size_t l, const pa_cvolume *c);

#ifdef __cplusplus
}
#endif

#endif
