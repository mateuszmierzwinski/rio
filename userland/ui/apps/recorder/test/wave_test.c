/* wave: a WAV header there and back, hostile files, a tone found in its band, the clock. */
#include "wave.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static void tone(int16_t *out, uint32_t channels, float hz, float rate, float level) {
    for (uint32_t i = 0; i < WAVE_WINDOW; i++) {
        int16_t v = (int16_t)(level * 32767.0f * sinf(2.0f * 3.14159265f * hz * (float)i / rate));
        for (uint32_t c = 0; c < channels; c++) {
            out[i * channels + c] = v;
        }
    }
}

static uint32_t loudest(const float *bands) {
    uint32_t at = 0;
    for (uint32_t b = 1; b < WAVE_BANDS; b++) {
        at = bands[b] > bands[at] ? b : at;
    }
    return at;
}

static void test_header_there_and_back(void) {
    struct wave_format f = {.rate = 48000, .channels = 2, .frames = 1000}, g;
    uint8_t file[WAVE_HEADER + 4000];
    memset(file, 0, sizeof file);
    wave_header(&f, file);
    CHECK(wave_parse(file, sizeof file, &g) == WAVE_HEADER && g.rate == 48000 && g.channels == 2 && g.frames == 1000);
    CHECK(wave_parse(file, WAVE_HEADER + 402u, &g) == WAVE_HEADER && g.frames == 100); /* cut short: what is there */
    f = (struct wave_format){.rate = 44100, .channels = 1, .frames = 7};
    wave_header(&f, file);
    CHECK(wave_parse(file, sizeof file, &g) == WAVE_HEADER && g.rate == 44100 && g.channels == 1 && g.frames == 7);
}

static void test_files_that_are_not(void) {
    struct wave_format f = {.rate = 48000, .channels = 2, .frames = 10}, g;
    uint8_t file[WAVE_HEADER + 40], bad[sizeof file];
    memset(file, 0, sizeof file);
    wave_header(&f, file);
    for (size_t n = 0; n < WAVE_HEADER; n++) {
        CHECK(wave_parse(file, n, &g) == 0); /* no read past any cut */
    }
    memcpy(bad, file, sizeof bad), bad[20] = 3; /* float samples */
    CHECK(wave_parse(bad, sizeof bad, &g) == 0);
    memcpy(bad, file, sizeof bad), bad[22] = 6; /* six channels */
    CHECK(wave_parse(bad, sizeof bad, &g) == 0);
    memcpy(bad, file, sizeof bad), bad[34] = 24; /* 24 bits */
    CHECK(wave_parse(bad, sizeof bad, &g) == 0);
    memcpy(bad, file, sizeof bad), memset(bad + 16, 0xff, 4); /* a format chunk longer than the file */
    CHECK(wave_parse(bad, sizeof bad, &g) == 0);
    memcpy(bad, file, sizeof bad), memset(bad + 40, 0xff, 4); /* data said to be 4 GiB */
    CHECK(wave_parse(bad, sizeof bad, &g) == WAVE_HEADER && g.frames == 10);
    memcpy(bad, file, sizeof bad), memcpy(bad + 12, "data", 4); /* samples before any shape */
    CHECK(wave_parse(bad, sizeof bad, &g) == 0);
    CHECK(wave_parse((const uint8_t *)"RIFFxxxxWAVE", 12, &g) == 0);
}

static void test_a_tone_is_in_its_band(void) {
    static int16_t frames[WAVE_WINDOW * 2u];
    float bands[WAVE_BANDS];
    static const float tones[] = {100.0f, 440.0f, 1000.0f, 5000.0f, 12000.0f};
    for (uint32_t t = 0; t < sizeof tones / sizeof tones[0]; t++) {
        uint32_t at;
        tone(frames, 2, tones[t], 48000.0f, 1.0f);
        wave_spectrum(frames, 2, 48000, bands);
        at = loudest(bands);
        CHECK(wave_band_edge(at, 48000) <= tones[t] + 47.0f && wave_band_edge(at + 1u, 48000) >= tones[t] - 47.0f);
        CHECK(bands[at] > 0.95f);
    }
    tone(frames, 1, 1000.0f, 44100.0f, 0.01f); /* 40 dB under full scale, one channel */
    wave_spectrum(frames, 1, 44100, bands);
    CHECK(bands[loudest(bands)] > 0.40f && bands[loudest(bands)] < 0.50f && bands[WAVE_BANDS - 1u] < 0.1f);
    memset(frames, 0, sizeof frames);
    wave_spectrum(frames, 2, 48000, bands);
    CHECK(bands[0] == 0.0f && bands[loudest(bands)] == 0.0f);
    wave_spectrum(frames, 2, 0, bands);
    CHECK(bands[5] == 0.0f);
}

static void test_bands_and_texts(void) {
    char clock[WAVE_CLOCK], name[WAVE_NAME];
    struct tm when = {.tm_year = 126, .tm_mon = 11, .tm_mday = 29, .tm_hour = 20, .tm_min = 30, .tm_sec = 5};
    for (uint32_t b = 0; b < WAVE_BANDS; b++) {
        CHECK(wave_band_edge(b, 48000) < wave_band_edge(b + 1u, 48000));
    }
    CHECK(fabsf(wave_band_edge(0, 48000) - 50.0f) < 0.01f && fabsf(wave_band_edge(WAVE_BANDS, 48000) - 16000.0f) < 1.0f);
    CHECK(fabsf(wave_band_edge(WAVE_BANDS, 16000) - 8000.0f) < 1.0f);
    wave_clock(48000u * 63u + 24000u, 48000, clock);
    CHECK(strcmp(clock, "1:03.5") == 0);
    wave_clock(0, 48000, clock);
    CHECK(strcmp(clock, "0:00.0") == 0);
    wave_clock(5, 0, clock);
    CHECK(strcmp(clock, "0:00.0") == 0);
    wave_file_name(&when, name);
    CHECK(strcmp(name, "recording-20261229-203005.wav") == 0);
}

int main(void) {
    test_header_there_and_back();
    test_files_that_are_not();
    test_a_tone_is_in_its_band();
    test_bands_and_texts();
    return failures == 0 ? 0 : 1;
}
