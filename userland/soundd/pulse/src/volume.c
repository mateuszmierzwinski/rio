/* volume — PulseAudio's volume arithmetic (plan E3.4): software volume is
 * cubic in amplitude, so linear = (v / NORM)^3. */
#include <math.h>
#include <stddef.h>
#include <stdio.h>

#include <pulse/volume.h>

pa_cvolume *pa_cvolume_init(pa_cvolume *a) {
    a->channels = 0;
    for (unsigned i = 0; i < PA_CHANNELS_MAX; i++) {
        a->values[i] = PA_VOLUME_INVALID;
    }
    return a;
}

pa_cvolume *pa_cvolume_set(pa_cvolume *a, unsigned channels, pa_volume_t v) {
    if (a == NULL || channels == 0 || channels > PA_CHANNELS_MAX) {
        return NULL;
    }
    a->channels = (uint8_t)channels;
    for (unsigned i = 0; i < channels; i++) {
        a->values[i] = PA_CLAMP_VOLUME(v);
    }
    return a;
}

int pa_cvolume_valid(const pa_cvolume *v) {
    if (v == NULL || v->channels == 0 || v->channels > PA_CHANNELS_MAX) {
        return 0;
    }
    for (unsigned i = 0; i < v->channels; i++) {
        if (!PA_VOLUME_IS_VALID(v->values[i])) {
            return 0;
        }
    }
    return 1;
}

int pa_cvolume_equal(const pa_cvolume *a, const pa_cvolume *b) {
    if (a->channels != b->channels) {
        return 0;
    }
    for (unsigned i = 0; i < a->channels; i++) {
        if (a->values[i] != b->values[i]) {
            return 0;
        }
    }
    return 1;
}

pa_volume_t pa_cvolume_avg(const pa_cvolume *a) {
    uint64_t sum = 0;
    if (!pa_cvolume_valid(a)) {
        return PA_VOLUME_MUTED;
    }
    for (unsigned i = 0; i < a->channels; i++) {
        sum += a->values[i];
    }
    return (pa_volume_t)(sum / a->channels);
}

pa_volume_t pa_cvolume_max(const pa_cvolume *a) {
    pa_volume_t m = PA_VOLUME_MUTED;
    for (unsigned i = 0; pa_cvolume_valid(a) && i < a->channels; i++) {
        m = a->values[i] > m ? a->values[i] : m;
    }
    return m;
}

pa_volume_t pa_cvolume_min(const pa_cvolume *a) {
    pa_volume_t m = PA_VOLUME_MAX;
    for (unsigned i = 0; pa_cvolume_valid(a) && i < a->channels; i++) {
        m = a->values[i] < m ? a->values[i] : m;
    }
    return pa_cvolume_valid(a) ? m : PA_VOLUME_MUTED;
}

int pa_cvolume_channels_equal_to(const pa_cvolume *a, pa_volume_t v) {
    for (unsigned i = 0; i < a->channels; i++) {
        if (a->values[i] != v) {
            return 0;
        }
    }
    return a->channels != 0;
}

pa_cvolume *pa_cvolume_scale(pa_cvolume *v, pa_volume_t max) {
    pa_volume_t now = pa_cvolume_max(v);
    for (unsigned i = 0; i < v->channels; i++) {
        v->values[i] = now == 0 ? max : (pa_volume_t)((uint64_t)v->values[i] * max / now);
    }
    return v;
}

pa_volume_t pa_sw_volume_from_linear(double v) {
    if (!(v > 0.0)) {
        return PA_VOLUME_MUTED;
    }
    v = cbrt(v) * PA_VOLUME_NORM;
    return v >= (double)PA_VOLUME_MAX ? PA_VOLUME_MAX : (pa_volume_t)lround(v);
}

double pa_sw_volume_to_linear(pa_volume_t v) {
    double f;
    if (v == PA_VOLUME_MUTED || !PA_VOLUME_IS_VALID(v)) {
        return 0.0;
    }
    f = (double)v / PA_VOLUME_NORM;
    return f * f * f;
}

pa_volume_t pa_sw_volume_multiply(pa_volume_t a, pa_volume_t b) {
    uint64_t r = ((uint64_t)a * b + PA_VOLUME_NORM / 2u) / PA_VOLUME_NORM;
    return r > PA_VOLUME_MAX ? PA_VOLUME_MAX : (pa_volume_t)r;
}

pa_cvolume *pa_sw_cvolume_multiply_scalar(pa_cvolume *dest, const pa_cvolume *a, pa_volume_t b) {
    if (dest == NULL || !pa_cvolume_valid(a) || !PA_VOLUME_IS_VALID(b)) {
        return NULL;
    }
    dest->channels = a->channels;
    for (unsigned i = 0; i < a->channels; i++) {
        dest->values[i] = pa_sw_volume_multiply(a->values[i], b);
    }
    return dest;
}

pa_volume_t pa_sw_volume_from_dB(double f) {
    return isinf(f) && f < 0 ? PA_VOLUME_MUTED : pa_sw_volume_from_linear(pow(10.0, f / 20.0));
}

double pa_sw_volume_to_dB(pa_volume_t v) {
    return v == PA_VOLUME_MUTED ? -INFINITY : 20.0 * log10(pa_sw_volume_to_linear(v));
}

/* -1 for a left position, 1 for a right one, 0 for the rest. */
static int side_of(pa_channel_position_t p) {
    switch (p) {
    case PA_CHANNEL_POSITION_FRONT_LEFT:
    case PA_CHANNEL_POSITION_REAR_LEFT:
    case PA_CHANNEL_POSITION_SIDE_LEFT: return -1;
    case PA_CHANNEL_POSITION_FRONT_RIGHT:
    case PA_CHANNEL_POSITION_REAR_RIGHT:
    case PA_CHANNEL_POSITION_SIDE_RIGHT: return 1;
    default: return 0;
    }
}

/* The loudest left and right volume, where the map has them. */
static void sides(const pa_cvolume *v, const pa_channel_map *map, pa_volume_t *left, pa_volume_t *right) {
    *left = *right = PA_VOLUME_MUTED;
    for (unsigned i = 0; i < v->channels && i < map->channels; i++) {
        pa_volume_t *side = side_of(map->map[i]) < 0 ? left : side_of(map->map[i]) > 0 ? right : NULL;
        if (side != NULL && v->values[i] > *side) {
            *side = v->values[i];
        }
    }
}

float pa_cvolume_get_balance(const pa_cvolume *v, const pa_channel_map *map) {
    pa_volume_t left, right;
    sides(v, map, &left, &right);
    if (left == right) {
        return 0.0f;
    }
    return left > right ? -1.0f + (float)right / (float)left : 1.0f - (float)left / (float)right;
}

pa_cvolume *pa_cvolume_set_balance(pa_cvolume *v, const pa_channel_map *map, float new_balance) {
    pa_volume_t left, right, m;
    if (v == NULL || map == NULL || !pa_channel_map_can_balance(map) || !(new_balance >= -1.0f) ||
        !(new_balance <= 1.0f)) {
        return NULL;
    }
    sides(v, map, &left, &right);
    m = left > right ? left : right;
    left = new_balance <= 0.0f ? m : (pa_volume_t)((1.0f - new_balance) * (float)m);
    right = new_balance >= 0.0f ? m : (pa_volume_t)((1.0f + new_balance) * (float)m);
    for (unsigned i = 0; i < v->channels && i < map->channels; i++) {
        int side = side_of(map->map[i]);
        v->values[i] = side < 0 ? left : side > 0 ? right : m;
    }
    return v;
}

char *pa_cvolume_snprint(char *s, size_t l, const pa_cvolume *c) {
    size_t at = 0;
    if (l == 0) {
        return s;
    }
    s[0] = '\0';
    for (unsigned i = 0; pa_cvolume_valid(c) && i < c->channels && at < l; i++) {
        int n = snprintf(s + at, l - at, "%s%u: %3u%%", i == 0 ? "" : " ", i,
                         (unsigned)(((uint64_t)c->values[i] * 100u + PA_VOLUME_NORM / 2u) / PA_VOLUME_NORM));
        at += n > 0 ? (size_t)n : 0u;
    }
    return s;
}
