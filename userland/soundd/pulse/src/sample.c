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
