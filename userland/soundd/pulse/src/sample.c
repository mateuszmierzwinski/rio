#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <pulse/sample.h>

static const size_t sizes[PA_SAMPLE_MAX] = {1, 1, 1, 2, 2, 4, 4, 4, 4, 3, 3, 4, 4};

size_t pa_sample_size_of_format(pa_sample_format_t f) {
    return f >= 0 && f < PA_SAMPLE_MAX ? sizes[f] : 0u;
}

int pa_sample_spec_valid(const pa_sample_spec *spec) {
    return spec != NULL && pa_sample_size_of_format(spec->format) != 0 && spec->rate > 0 &&
           spec->rate <= PA_RATE_MAX && spec->channels > 0 && spec->channels <= PA_CHANNELS_MAX;
}

size_t pa_sample_size(const pa_sample_spec *spec) {
    return spec != NULL ? pa_sample_size_of_format(spec->format) : 0u;
}

size_t pa_frame_size(const pa_sample_spec *spec) {
    return pa_sample_spec_valid(spec) ? pa_sample_size(spec) * spec->channels : 0u;
}

pa_usec_t pa_bytes_to_usec(uint64_t length, const pa_sample_spec *spec) {
    size_t frame = pa_frame_size(spec);
    return frame == 0 ? 0u : length / frame * 1000000u / spec->rate;
}

size_t pa_usec_to_bytes(pa_usec_t t, const pa_sample_spec *spec) {
    size_t frame = pa_frame_size(spec);
    return frame == 0 ? 0u : (size_t)(t * spec->rate / 1000000u) * frame;
}

static const char *const format_names[PA_SAMPLE_MAX] = {
    "u8", "aLaw", "uLaw", "s16le", "s16be", "float32le", "float32be", "s32le", "s32be", "s24le", "s24be",
    "s24-32le", "s24-32be",
};

int pa_sample_format_valid(unsigned format) { return format < (unsigned)PA_SAMPLE_MAX; }

int pa_sample_rate_valid(uint32_t rate) { return rate > 0 && rate <= PA_RATE_MAX; }

int pa_channels_valid(uint8_t channels) { return channels > 0 && channels <= PA_CHANNELS_MAX; }

pa_sample_spec *pa_sample_spec_init(pa_sample_spec *spec) {
    spec->format = PA_SAMPLE_INVALID, spec->rate = 0, spec->channels = 0;
    return spec;
}

int pa_sample_spec_equal(const pa_sample_spec *a, const pa_sample_spec *b) {
    return a->format == b->format && a->rate == b->rate && a->channels == b->channels;
}

const char *pa_sample_format_to_string(pa_sample_format_t f) {
    return f >= 0 && f < PA_SAMPLE_MAX ? format_names[f] : NULL;
}

/* The names PulseAudio documents, the native-endian spellings among them. */
pa_sample_format_t pa_parse_sample_format(const char *format) {
    static const struct {
        const char *name;
        pa_sample_format_t format;
    } aliases[] = {{"s16", PA_SAMPLE_S16NE}, {"s16ne", PA_SAMPLE_S16NE}, {"float32", PA_SAMPLE_FLOAT32NE},
                   {"float32ne", PA_SAMPLE_FLOAT32NE}, {"s32", PA_SAMPLE_S32NE}, {"s32ne", PA_SAMPLE_S32NE},
                   {"s24", PA_SAMPLE_S24LE}, {"s24ne", PA_SAMPLE_S24LE}, {"alaw", PA_SAMPLE_ALAW},
                   {"ulaw", PA_SAMPLE_ULAW}};
    for (int f = 0; format != NULL && f < PA_SAMPLE_MAX; f++) {
        if (strcasecmp(format, format_names[f]) == 0) {
            return (pa_sample_format_t)f;
        }
    }
    for (size_t i = 0; format != NULL && i < sizeof aliases / sizeof aliases[0]; i++) {
        if (strcasecmp(format, aliases[i].name) == 0) {
            return aliases[i].format;
        }
    }
    return PA_SAMPLE_INVALID;
}

char *pa_sample_spec_snprint(char *s, size_t l, const pa_sample_spec *spec) {
    if (!pa_sample_spec_valid(spec)) {
        snprintf(s, l, "(invalid)");
    } else {
        snprintf(s, l, "%s %uch %uHz", format_names[spec->format], spec->channels, spec->rate);
    }
    return s;
}
