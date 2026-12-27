/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_CHANNELMAP_H
#define RIO_PULSE_CHANNELMAP_H

#include <stddef.h>
#include <stdint.h>

#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum pa_channel_position {
    PA_CHANNEL_POSITION_INVALID = -1,
    PA_CHANNEL_POSITION_MONO = 0,
    PA_CHANNEL_POSITION_FRONT_LEFT = 1,
    PA_CHANNEL_POSITION_FRONT_RIGHT = 2,
    PA_CHANNEL_POSITION_FRONT_CENTER = 3,
    PA_CHANNEL_POSITION_REAR_CENTER = 4,
    PA_CHANNEL_POSITION_REAR_LEFT = 5,
    PA_CHANNEL_POSITION_REAR_RIGHT = 6,
    PA_CHANNEL_POSITION_LFE = 7,
    PA_CHANNEL_POSITION_FRONT_LEFT_OF_CENTER = 8,
    PA_CHANNEL_POSITION_FRONT_RIGHT_OF_CENTER = 9,
    PA_CHANNEL_POSITION_SIDE_LEFT = 10,
    PA_CHANNEL_POSITION_SIDE_RIGHT = 11,
    PA_CHANNEL_POSITION_AUX0 = 12,
    PA_CHANNEL_POSITION_AUX1 = 13,
    PA_CHANNEL_POSITION_AUX2 = 14,
    PA_CHANNEL_POSITION_AUX3 = 15,
    PA_CHANNEL_POSITION_AUX4 = 16,
    PA_CHANNEL_POSITION_AUX5 = 17,
    PA_CHANNEL_POSITION_AUX6 = 18,
    PA_CHANNEL_POSITION_AUX7 = 19,
    PA_CHANNEL_POSITION_AUX8 = 20,
    PA_CHANNEL_POSITION_AUX9 = 21,
    PA_CHANNEL_POSITION_AUX10 = 22,
    PA_CHANNEL_POSITION_AUX11 = 23,
    PA_CHANNEL_POSITION_AUX12 = 24,
    PA_CHANNEL_POSITION_AUX13 = 25,
    PA_CHANNEL_POSITION_AUX14 = 26,
    PA_CHANNEL_POSITION_AUX15 = 27,
    PA_CHANNEL_POSITION_AUX16 = 28,
    PA_CHANNEL_POSITION_AUX17 = 29,
    PA_CHANNEL_POSITION_AUX18 = 30,
    PA_CHANNEL_POSITION_AUX19 = 31,
    PA_CHANNEL_POSITION_AUX20 = 32,
    PA_CHANNEL_POSITION_AUX21 = 33,
    PA_CHANNEL_POSITION_AUX22 = 34,
    PA_CHANNEL_POSITION_AUX23 = 35,
    PA_CHANNEL_POSITION_AUX24 = 36,
    PA_CHANNEL_POSITION_AUX25 = 37,
    PA_CHANNEL_POSITION_AUX26 = 38,
    PA_CHANNEL_POSITION_AUX27 = 39,
    PA_CHANNEL_POSITION_AUX28 = 40,
    PA_CHANNEL_POSITION_AUX29 = 41,
    PA_CHANNEL_POSITION_AUX30 = 42,
    PA_CHANNEL_POSITION_AUX31 = 43,
    PA_CHANNEL_POSITION_TOP_CENTER = 44,
    PA_CHANNEL_POSITION_TOP_FRONT_LEFT = 45,
    PA_CHANNEL_POSITION_TOP_FRONT_RIGHT = 46,
    PA_CHANNEL_POSITION_TOP_FRONT_CENTER = 47,
    PA_CHANNEL_POSITION_TOP_REAR_LEFT = 48,
    PA_CHANNEL_POSITION_TOP_REAR_RIGHT = 49,
    PA_CHANNEL_POSITION_TOP_REAR_CENTER = 50,
    PA_CHANNEL_POSITION_MAX = 51,
    PA_CHANNEL_POSITION_LEFT = PA_CHANNEL_POSITION_FRONT_LEFT,
    PA_CHANNEL_POSITION_RIGHT = PA_CHANNEL_POSITION_FRONT_RIGHT,
    PA_CHANNEL_POSITION_CENTER = PA_CHANNEL_POSITION_FRONT_CENTER,
    PA_CHANNEL_POSITION_SUBWOOFER = PA_CHANNEL_POSITION_LFE
} pa_channel_position_t;

typedef enum pa_channel_map_def {
    PA_CHANNEL_MAP_AIFF = 0,
    PA_CHANNEL_MAP_ALSA = 1,
    PA_CHANNEL_MAP_AUX = 2,
    PA_CHANNEL_MAP_WAVEEX = 3,
    PA_CHANNEL_MAP_OSS = 4,
    PA_CHANNEL_MAP_DEF_MAX = 5,
    PA_CHANNEL_MAP_DEFAULT = PA_CHANNEL_MAP_AIFF
} pa_channel_map_def_t;

typedef struct pa_channel_map {
    uint8_t channels;
    pa_channel_position_t map[PA_CHANNELS_MAX];
} pa_channel_map;

#define PA_CHANNEL_MAP_SNPRINT_MAX 336

pa_channel_map *pa_channel_map_init(pa_channel_map *m);
pa_channel_map *pa_channel_map_init_mono(pa_channel_map *m);
pa_channel_map *pa_channel_map_init_stereo(pa_channel_map *m);
/* A standard layout for 1 to 8 channels (AUX positions past that); NULL if none. */
pa_channel_map *pa_channel_map_init_auto(pa_channel_map *m, unsigned channels, pa_channel_map_def_t def);
pa_channel_map *pa_channel_map_init_extend(pa_channel_map *m, unsigned channels, pa_channel_map_def_t def);
int pa_channel_map_valid(const pa_channel_map *map);
int pa_channel_map_compatible(const pa_channel_map *map, const pa_sample_spec *ss);
int pa_channel_map_equal(const pa_channel_map *a, const pa_channel_map *b);
int pa_channel_map_has_position(const pa_channel_map *map, pa_channel_position_t p);
int pa_channel_map_can_balance(const pa_channel_map *map);
int pa_channel_map_can_fade(const pa_channel_map *map);
const char *pa_channel_position_to_string(pa_channel_position_t pos);
char *pa_channel_map_snprint(char *s, size_t l, const pa_channel_map *map);
/* The map's well-known name ("mono", "stereo"), or NULL when it has none
 * here: soundd's sink is stereo, and nothing else is named. */
const char *pa_channel_map_to_name(const pa_channel_map *map);

#ifdef __cplusplus
}
#endif

#endif
