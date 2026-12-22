#include "convert.h"

#include <math.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24;
}

static int16_t from_float(uint32_t bits) {
    float f;
    memcpy(&f, &bits, sizeof f);
    if (!(f > -1.0f)) {
        return f != f ? 0 : INT16_MIN; /* NaN: silence */
    }
    return f >= 1.0f ? INT16_MAX : (int16_t)lrintf(f * 32767.0f);
}

/* G.711 A-law, as the standard defines its expansion. */
static int16_t from_alaw(uint8_t a) {
    int32_t v, seg;
    a ^= 0x55u;
    v = (a & 0x0f) << 4;
    seg = (a & 0x70) >> 4;
    v = seg == 0 ? v + 8 : seg == 1 ? v + 0x108 : (v + 0x108) << (seg - 1);
    return (int16_t)((a & 0x80) != 0 ? v : -v);
}

/* G.711 mu-law. */
static int16_t from_ulaw(uint8_t u) {
    int32_t v;
    u = (uint8_t)~u;
    v = (((u & 0x0f) << 3) + 0x84) << ((u & 0x70) >> 4);
    return (int16_t)((u & 0x80) != 0 ? 0x84 - v : v - 0x84);
}

int16_t convert_sample(pa_sample_format_t f, const uint8_t *in) {
    switch (f) {
    case PA_SAMPLE_U8: return (int16_t)(((int32_t)in[0] - 128) * 256);
    case PA_SAMPLE_ALAW: return from_alaw(in[0]);
    case PA_SAMPLE_ULAW: return from_ulaw(in[0]);
    case PA_SAMPLE_S16LE: return (int16_t)(uint16_t)(in[0] | in[1] << 8);
    case PA_SAMPLE_S16BE: return (int16_t)(uint16_t)(in[1] | in[0] << 8);
    case PA_SAMPLE_FLOAT32LE: return from_float(le32(in));
    case PA_SAMPLE_FLOAT32BE: return from_float(be32(in));
    case PA_SAMPLE_S32LE: return (int16_t)(uint16_t)(le32(in) >> 16);
    case PA_SAMPLE_S32BE: return (int16_t)(uint16_t)(be32(in) >> 16);
    case PA_SAMPLE_S24LE: return (int16_t)(uint16_t)(in[1] | in[2] << 8);
    case PA_SAMPLE_S24BE: return (int16_t)(uint16_t)(in[1] | in[0] << 8);
    case PA_SAMPLE_S24_32LE: return (int16_t)(uint16_t)(le32(in) >> 8);
    case PA_SAMPLE_S24_32BE: return (int16_t)(uint16_t)(be32(in) >> 8);
    default: return 0;
    }
}

void convert_frames(const pa_sample_spec *spec, const uint8_t *in, size_t frames, int16_t *out,
                    uint32_t out_channels) {
    size_t sample = pa_sample_size_of_format(spec->format), frame = sample * spec->channels;
    for (size_t i = 0; i < frames; i++) {
        const uint8_t *f = in + i * frame;
        for (uint32_t c = 0; c < out_channels; c++) {
            out[i * out_channels + c] = convert_sample(spec->format, f + (c < spec->channels ? c : 0u) * sample);
        }
    }
}
