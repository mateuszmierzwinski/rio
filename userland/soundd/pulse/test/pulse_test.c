#include <math.h>
#include <string.h>

#include <pulse/channelmap.h>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <pulse/volume.h>

#include "check.h"
#include "convert.h"

static void test_sizes_and_specs(void) {
    pa_sample_spec ok = {PA_SAMPLE_FLOAT32LE, 44100, 2};
    CHECK(pa_sample_size_of_format(PA_SAMPLE_S24LE) == 3 && pa_sample_size_of_format(PA_SAMPLE_INVALID) == 0);
    CHECK(pa_sample_size_of_format(PA_SAMPLE_MAX) == 0 && pa_sample_size_of_format((pa_sample_format_t)99) == 0);
    CHECK(pa_frame_size(&ok) == 8 && pa_sample_spec_valid(&ok));
    CHECK(pa_bytes_to_usec(44100u * 8u, &ok) == 1000000u && pa_usec_to_bytes(1000000u, &ok) == 44100u * 8u);
    static const pa_sample_spec bad[] = {{PA_SAMPLE_S16LE, 0, 2}, {PA_SAMPLE_S16LE, PA_RATE_MAX + 1u, 2},
                                         {PA_SAMPLE_S16LE, 48000, 0}, {PA_SAMPLE_S16LE, 48000, 33},
                                         {PA_SAMPLE_INVALID, 48000, 2}, {(pa_sample_format_t)13, 48000, 2}};
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(!pa_sample_spec_valid(&bad[i]) && pa_frame_size(&bad[i]) == 0 && pa_bytes_to_usec(100, &bad[i]) == 0);
    }
    CHECK(!pa_sample_spec_valid(NULL));
}

static void test_every_format_converts(void) {
    const uint8_t u8[] = {0xc0}, s16le[] = {0x00, 0x40}, s16be[] = {0x40, 0x00}, s32le[] = {0, 0, 0x00, 0x40};
    const uint8_t s24le[] = {0x00, 0x00, 0x40}, s24be[] = {0x40, 0x00, 0x00}, s2432le[] = {0, 0, 0x40, 0};
    float half = 0.5f, big = 7.0f, nan = NAN;
    uint8_t f[4];
    CHECK(convert_sample(PA_SAMPLE_U8, u8) == 16384 && convert_sample(PA_SAMPLE_S16LE, s16le) == 16384);
    CHECK(convert_sample(PA_SAMPLE_S16BE, s16be) == 16384 && convert_sample(PA_SAMPLE_S32LE, s32le) == 16384);
    CHECK(convert_sample(PA_SAMPLE_S24LE, s24le) == 16384 && convert_sample(PA_SAMPLE_S24BE, s24be) == 16384);
    CHECK(convert_sample(PA_SAMPLE_S24_32LE, s2432le) == 16384);
    memcpy(f, &half, 4);
    CHECK(convert_sample(PA_SAMPLE_FLOAT32LE, f) == 16384 || convert_sample(PA_SAMPLE_FLOAT32LE, f) == 16383);
    memcpy(f, &big, 4);
    CHECK(convert_sample(PA_SAMPLE_FLOAT32LE, f) == INT16_MAX);
    memcpy(f, &nan, 4);
    CHECK(convert_sample(PA_SAMPLE_FLOAT32LE, f) == 0);
    CHECK(convert_sample(PA_SAMPLE_ULAW, (const uint8_t[]){0xff}) == 0 && convert_sample(PA_SAMPLE_ALAW, (const uint8_t[]){0xd5}) == 8);
    CHECK(convert_sample(PA_SAMPLE_ULAW, (const uint8_t[]){0x80}) == 32124 && convert_sample(PA_SAMPLE_ULAW, (const uint8_t[]){0x00}) == -32124);
    CHECK(convert_sample(PA_SAMPLE_INVALID, s16le) == 0);
}

/* Six channels become their first two; mono stays mono. */
static void test_frames_keep_the_first_channels(void) {
    const pa_sample_spec six = {PA_SAMPLE_S16LE, 48000, 6};
    int16_t in[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}, out[4];
    convert_frames(&six, (const uint8_t *)in, 2, out, 2);
    CHECK(out[0] == 1 && out[1] == 2 && out[2] == 7 && out[3] == 8);
    const pa_sample_spec mono = {PA_SAMPLE_S16LE, 48000, 1};
    convert_frames(&mono, (const uint8_t *)in, 3, out, 1);
    CHECK(out[0] == 1 && out[2] == 3);
}

/* What a program asking wrongly, or with no server, is told. */
static void test_the_simple_api_refuses(void) {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, 48000, 2};
    const pa_sample_spec bad = {PA_SAMPLE_S16LE, 0, 2};
    int error = 0;
    CHECK(pa_simple_new(NULL, "t", PA_STREAM_PLAYBACK, NULL, "s", NULL, NULL, NULL, &error) == NULL &&
          error == PA_ERR_INVALID);
    CHECK(pa_simple_new(NULL, "t", PA_STREAM_PLAYBACK, NULL, "s", &bad, NULL, NULL, &error) == NULL &&
          error == PA_ERR_INVALID);
    CHECK(pa_simple_new(NULL, "t", PA_STREAM_RECORD, NULL, "s", &ss, NULL, NULL, &error) == NULL &&
          error == PA_ERR_NOTSUPPORTED);
    CHECK(pa_simple_new(NULL, "t", PA_STREAM_PLAYBACK, NULL, "s", &ss, NULL, NULL, &error) == NULL &&
          error == PA_ERR_CONNECTIONREFUSED); /* no soundd on the host */
    CHECK(pa_simple_write(NULL, "x", 1, &error) == -1 && error == PA_ERR_INVALID);
    CHECK(pa_simple_drain(NULL, NULL) == -1 && pa_simple_flush(NULL, NULL) == -1);
    CHECK(strcmp(pa_strerror(PA_ERR_NOTSUPPORTED), "Not supported") == 0 && pa_strerror(-5) != NULL &&
          pa_strerror(1000) != NULL);
    pa_simple_free(NULL);
}

/* What VLC's output asks beyond the rest: a volume times a scalar, a map's name. */
static void test_scaled_volumes_and_map_names(void) {
    pa_cvolume v, out;
    pa_channel_map map;
    pa_cvolume_set(&v, 2, PA_VOLUME_NORM / 2u);
    CHECK(pa_sw_cvolume_multiply_scalar(&out, &v, PA_VOLUME_NORM) == &out && out.channels == 2 && out.values[1] == PA_VOLUME_NORM / 2u);
    CHECK(pa_sw_cvolume_multiply_scalar(&v, &v, PA_VOLUME_NORM / 2u) == &v && v.values[0] == PA_VOLUME_NORM / 4u);
    CHECK(pa_sw_cvolume_multiply_scalar(&out, pa_cvolume_init(&v), PA_VOLUME_NORM) == NULL);
    CHECK(strcmp(pa_channel_map_to_name(pa_channel_map_init_stereo(&map)), "stereo") == 0);
    CHECK(strcmp(pa_channel_map_to_name(pa_channel_map_init_mono(&map)), "mono") == 0);
    CHECK(pa_channel_map_to_name(pa_channel_map_init_auto(&map, 6, PA_CHANNEL_MAP_DEFAULT)) == NULL);
    CHECK(pa_channel_map_to_name(pa_channel_map_init(&map)) == NULL);
}

int main(void) {
    RUN(test_scaled_volumes_and_map_names);
    RUN(test_sizes_and_specs);
    RUN(test_every_format_converts);
    RUN(test_frames_keep_the_first_channels);
    RUN(test_the_simple_api_refuses);
    return check_failures != 0;
}
