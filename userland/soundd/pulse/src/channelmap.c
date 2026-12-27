/* channelmap — channel maps (plan E3.4). The standard layouts for 1 to 8
 * channels are the AIFF order PulseAudio's default names. */
#include <stdio.h>
#include <string.h>

#include <pulse/channelmap.h>

#define P(x) PA_CHANNEL_POSITION_##x

static const pa_channel_position_t layouts[8][8] = {
    {P(MONO)},
    {P(FRONT_LEFT), P(FRONT_RIGHT)},
    {P(FRONT_LEFT), P(FRONT_RIGHT), P(FRONT_CENTER)},
    {P(FRONT_LEFT), P(FRONT_RIGHT), P(REAR_LEFT), P(REAR_RIGHT)},
    {P(FRONT_LEFT), P(FRONT_RIGHT), P(FRONT_CENTER), P(REAR_LEFT), P(REAR_RIGHT)},
    {P(FRONT_LEFT), P(FRONT_RIGHT), P(FRONT_CENTER), P(LFE), P(REAR_LEFT), P(REAR_RIGHT)},
    {P(FRONT_LEFT), P(FRONT_RIGHT), P(FRONT_CENTER), P(LFE), P(REAR_CENTER), P(SIDE_LEFT), P(SIDE_RIGHT)},
    {P(FRONT_LEFT), P(FRONT_RIGHT), P(FRONT_CENTER), P(LFE), P(REAR_LEFT), P(REAR_RIGHT), P(SIDE_LEFT),
     P(SIDE_RIGHT)},
};

static const char *const names[PA_CHANNEL_POSITION_MAX] = {
    "mono", "front-left", "front-right", "front-center", "rear-center", "rear-left", "rear-right", "lfe",
    "front-left-of-center", "front-right-of-center", "side-left", "side-right",
    "aux0", "aux1", "aux2", "aux3", "aux4", "aux5", "aux6", "aux7", "aux8", "aux9", "aux10", "aux11", "aux12",
    "aux13", "aux14", "aux15", "aux16", "aux17", "aux18", "aux19", "aux20", "aux21", "aux22", "aux23", "aux24",
    "aux25", "aux26", "aux27", "aux28", "aux29", "aux30", "aux31",
    "top-center", "top-front-left", "top-front-right", "top-front-center", "top-rear-left", "top-rear-right",
    "top-rear-center",
};

pa_channel_map *pa_channel_map_init(pa_channel_map *m) {
    m->channels = 0;
    for (unsigned i = 0; i < PA_CHANNELS_MAX; i++) {
        m->map[i] = PA_CHANNEL_POSITION_INVALID;
    }
    return m;
}

pa_channel_map *pa_channel_map_init_mono(pa_channel_map *m) { return pa_channel_map_init_auto(m, 1, PA_CHANNEL_MAP_DEFAULT); }

pa_channel_map *pa_channel_map_init_stereo(pa_channel_map *m) {
    return pa_channel_map_init_auto(m, 2, PA_CHANNEL_MAP_DEFAULT);
}

pa_channel_map *pa_channel_map_init_auto(pa_channel_map *m, unsigned channels, pa_channel_map_def_t def) {
    if (m == NULL || channels == 0 || channels > 8u || (def != PA_CHANNEL_MAP_DEFAULT && def != PA_CHANNEL_MAP_AUX)) {
        return NULL;
    }
    pa_channel_map_init(m);
    m->channels = (uint8_t)channels;
    for (unsigned i = 0; i < channels; i++) {
        m->map[i] = def == PA_CHANNEL_MAP_AUX ? (pa_channel_position_t)(P(AUX0) + (int)i) : layouts[channels - 1u][i];
    }
    return m;
}

pa_channel_map *pa_channel_map_init_extend(pa_channel_map *m, unsigned channels, pa_channel_map_def_t def) {
    if (m == NULL || channels == 0 || channels > PA_CHANNELS_MAX) {
        return NULL;
    }
    if (pa_channel_map_init_auto(m, channels <= 8u ? channels : 8u, def) == NULL) {
        return NULL;
    }
    for (unsigned i = m->channels; i < channels; i++) {
        m->map[i] = (pa_channel_position_t)(P(AUX0) + (int)(i - m->channels));
    }
    m->channels = (uint8_t)channels;
    return m;
}

int pa_channel_map_valid(const pa_channel_map *map) {
    if (map == NULL || map->channels == 0 || map->channels > PA_CHANNELS_MAX) {
        return 0;
    }
    for (unsigned i = 0; i < map->channels; i++) {
        if (map->map[i] < 0 || map->map[i] >= PA_CHANNEL_POSITION_MAX) {
            return 0;
        }
    }
    return 1;
}

int pa_channel_map_compatible(const pa_channel_map *map, const pa_sample_spec *ss) {
    return pa_channel_map_valid(map) && ss != NULL && map->channels == ss->channels;
}

int pa_channel_map_equal(const pa_channel_map *a, const pa_channel_map *b) {
    return a->channels == b->channels && memcmp(a->map, b->map, a->channels * sizeof a->map[0]) == 0;
}

int pa_channel_map_has_position(const pa_channel_map *map, pa_channel_position_t p) {
    for (unsigned i = 0; pa_channel_map_valid(map) && i < map->channels; i++) {
        if (map->map[i] == p) {
            return 1;
        }
    }
    return 0;
}

static const pa_channel_position_t lefts[] = {P(FRONT_LEFT), P(REAR_LEFT), P(SIDE_LEFT)};
static const pa_channel_position_t rights[] = {P(FRONT_RIGHT), P(REAR_RIGHT), P(SIDE_RIGHT)};
static const pa_channel_position_t fronts[] = {P(FRONT_LEFT), P(FRONT_RIGHT)};
static const pa_channel_position_t rears[] = {P(REAR_LEFT), P(REAR_RIGHT)};

/* Whether the map has any of the n positions. */
static int has_any(const pa_channel_map *map, const pa_channel_position_t *set, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (pa_channel_map_has_position(map, set[i])) {
            return 1;
        }
    }
    return 0;
}

#define HAS_ANY(map, set) has_any((map), (set), sizeof(set) / sizeof((set)[0]))

int pa_channel_map_can_balance(const pa_channel_map *map) { return HAS_ANY(map, lefts) && HAS_ANY(map, rights); }

int pa_channel_map_can_fade(const pa_channel_map *map) { return HAS_ANY(map, fronts) && HAS_ANY(map, rears); }

const char *pa_channel_position_to_string(pa_channel_position_t pos) {
    return pos >= 0 && pos < PA_CHANNEL_POSITION_MAX ? names[pos] : NULL;
}

char *pa_channel_map_snprint(char *s, size_t l, const pa_channel_map *map) {
    size_t at = 0;
    if (l == 0) {
        return s;
    }
    snprintf(s, l, "%s", pa_channel_map_valid(map) ? "" : "(invalid)");
    for (unsigned i = 0; pa_channel_map_valid(map) && i < map->channels && at < l; i++) {
        int n = snprintf(s + at, l - at, "%s%s", i == 0 ? "" : ",", names[map->map[i]]);
        at += n > 0 ? (size_t)n : 0u;
    }
    return s;
}

const char *pa_channel_map_to_name(const pa_channel_map *map) {
    pa_channel_map stereo;
    if (!pa_channel_map_valid(map)) {
        return NULL;
    }
    if (map->channels == 1 && map->map[0] == PA_CHANNEL_POSITION_MONO) {
        return "mono";
    }
    return pa_channel_map_equal(map, pa_channel_map_init_stereo(&stereo)) ? "stereo" : NULL;
}
