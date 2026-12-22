/* format — format infos (plan E3.4): an encoding and a property list holding
 * the PCM parameters as PulseAudio's documented keys, with JSON values as it
 * writes them (a string quoted, a number bare). RIO plays PCM only. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pulse/format.h>

static const char *const encoding_names[PA_ENCODING_MAX] = {
    "any", "pcm", "ac3-iec61937", "eac3-iec61937", "mpeg-iec61937", "dts-iec61937", "mpeg2-aac-iec61937",
    "truehd-iec61937", "dtshd-iec61937",
};

pa_format_info *pa_format_info_new(void) {
    pa_format_info *f = calloc(1, sizeof *f);
    if (f != NULL) {
        f->encoding = PA_ENCODING_INVALID, f->plist = pa_proplist_new();
    }
    if (f != NULL && f->plist == NULL) {
        free(f);
        return NULL;
    }
    return f;
}

pa_format_info *pa_format_info_copy(const pa_format_info *src) {
    pa_format_info *f = pa_format_info_new();
    if (f != NULL && src != NULL) {
        f->encoding = src->encoding;
        pa_proplist_update(f->plist, PA_UPDATE_REPLACE, src->plist);
    }
    return f;
}

void pa_format_info_free(pa_format_info *f) {
    if (f != NULL) {
        pa_proplist_free(f->plist);
        free(f);
    }
}

int pa_format_info_valid(const pa_format_info *f) {
    return f != NULL && f->encoding >= 0 && f->encoding < PA_ENCODING_MAX && f->plist != NULL;
}

int pa_format_info_is_pcm(const pa_format_info *f) { return f != NULL && f->encoding == PA_ENCODING_PCM; }

const char *pa_encoding_to_string(pa_encoding_t e) {
    return e >= 0 && e < PA_ENCODING_MAX ? encoding_names[e] : NULL;
}

void pa_format_info_set_sample_format(pa_format_info *f, pa_sample_format_t sf) {
    const char *name = pa_sample_format_to_string(sf);
    if (name != NULL) {
        pa_proplist_setf(f->plist, PA_PROP_FORMAT_SAMPLE_FORMAT, "\"%s\"", name);
    }
}

void pa_format_info_set_rate(pa_format_info *f, int rate) { pa_proplist_setf(f->plist, PA_PROP_FORMAT_RATE, "%d", rate); }

void pa_format_info_set_channels(pa_format_info *f, int channels) {
    pa_proplist_setf(f->plist, PA_PROP_FORMAT_CHANNELS, "%d", channels);
}

void pa_format_info_set_channel_map(pa_format_info *f, const pa_channel_map *map) {
    char text[PA_CHANNEL_MAP_SNPRINT_MAX];
    if (pa_channel_map_valid(map)) {
        pa_proplist_setf(f->plist, PA_PROP_FORMAT_CHANNEL_MAP, "\"%s\"", pa_channel_map_snprint(text, sizeof text, map));
    }
}

/* A number property's value; -1 if absent or not a number. */
static long number_of(const pa_format_info *f, const char *key) {
    const char *v = pa_proplist_gets(f->plist, key);
    char *end = NULL;
    long n = v != NULL ? strtol(v, &end, 10) : -1;
    return v != NULL && end != v && *end == '\0' ? n : -1;
}

/* A quoted string property's text without its quotes, into buf; NULL if absent. */
static const char *string_of(const pa_format_info *f, const char *key, char *buf, size_t size) {
    const char *v = pa_proplist_gets(f->plist, key);
    size_t n = v != NULL ? strlen(v) : 0u;
    if (n < 2u || v[0] != '"' || v[n - 1u] != '"' || n - 2u >= size) {
        return NULL;
    }
    memcpy(buf, v + 1, n - 2u);
    buf[n - 2u] = '\0';
    return buf;
}

int pa_format_info_to_sample_spec(const pa_format_info *f, pa_sample_spec *ss, pa_channel_map *map) {
    char name[32];
    long rate, channels;
    if (!pa_format_info_is_pcm(f) || ss == NULL) {
        return -3; /* -PA_ERR_INVALID */
    }
    rate = number_of(f, PA_PROP_FORMAT_RATE), channels = number_of(f, PA_PROP_FORMAT_CHANNELS);
    ss->format = pa_parse_sample_format(string_of(f, PA_PROP_FORMAT_SAMPLE_FORMAT, name, sizeof name));
    ss->rate = rate > 0 && rate <= (long)PA_RATE_MAX ? (uint32_t)rate : 0u;
    ss->channels = channels > 0 && channels <= (long)PA_CHANNELS_MAX ? (uint8_t)channels : 0u;
    if (!pa_sample_spec_valid(ss)) {
        return -3;
    }
    if (map != NULL) {
        pa_channel_map_init_extend(map, ss->channels, PA_CHANNEL_MAP_DEFAULT);
    }
    return 0;
}
