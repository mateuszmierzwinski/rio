/* RIO's libpulse (plan E3.4): the simple API, for playback onto soundd's
 * streams (see sample.h for what this is). Recording is not supported: the
 * board has no capture path (PA_ERR_NOTSUPPORTED). */
#ifndef RIO_PULSE_SIMPLE_H
#define RIO_PULSE_SIMPLE_H

#include <stddef.h>

#include <pulse/channelmap.h>
#include <pulse/def.h>
#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pa_simple pa_simple;

pa_simple *pa_simple_new(const char *server, const char *name, pa_stream_direction_t dir, const char *dev,
                         const char *stream_name, const pa_sample_spec *ss, const pa_channel_map *map,
                         const pa_buffer_attr *attr, int *error);
void pa_simple_free(pa_simple *s);
int pa_simple_write(pa_simple *s, const void *data, size_t bytes, int *error);
int pa_simple_drain(pa_simple *s, int *error);
int pa_simple_read(pa_simple *s, void *data, size_t bytes, int *error);
pa_usec_t pa_simple_get_latency(pa_simple *s, int *error);
int pa_simple_flush(pa_simple *s, int *error);

#ifdef __cplusplus
}
#endif

#endif
