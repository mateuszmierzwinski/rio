/* RIO's libpulse (plan E3.4): channel maps, as far as programs pass them in
 * (see sample.h for what this is). RIO plays the first two channels. */
#ifndef RIO_PULSE_CHANNELMAP_H
#define RIO_PULSE_CHANNELMAP_H

#include <stdint.h>

#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int pa_channel_position_t;

typedef struct pa_channel_map {
    uint8_t channels;
    pa_channel_position_t map[PA_CHANNELS_MAX];
} pa_channel_map;

#ifdef __cplusplus
}
#endif

#endif
