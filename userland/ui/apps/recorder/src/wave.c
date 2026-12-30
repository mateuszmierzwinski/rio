/* wave — see wave.h. */
#include "wave.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LOWEST_HZ 50.0f
#define HIGHEST_HZ 16000.0f
#define FLOOR_DB 72.0f
#define FORMAT_PCM 1u
#define PI 3.14159265358979f

static void put16(uint8_t *at, uint32_t v) {
    at[0] = (uint8_t)v, at[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *at, uint32_t v) {
    put16(at, v), put16(at + 2, v >> 16);
}

static uint32_t get16(const uint8_t *at) {
    return (uint32_t)at[0] | (uint32_t)at[1] << 8;
}

static uint32_t get32(const uint8_t *at) {
    return get16(at) | get16(at + 2) << 16;
}

void wave_header(const struct wave_format *f, uint8_t out[WAVE_HEADER]) {
    uint32_t frame = f->channels * 2u, bytes = f->frames * frame;
    memcpy(out, "RIFF", 4), put32(out + 4, 36u + bytes), memcpy(out + 8, "WAVEfmt ", 8);
    put32(out + 16, 16u), put16(out + 20, FORMAT_PCM), put16(out + 22, f->channels);
    put32(out + 24, f->rate), put32(out + 28, f->rate * frame), put16(out + 32, frame), put16(out + 34, 16u);
    memcpy(out + 36, "data", 4), put32(out + 40, bytes);
}

/* The "fmt " chunk at `at` taken into `f`: false for a shape this does not play. */
static bool take_format(const uint8_t *at, uint32_t size, struct wave_format *f) {
    if (size < 16u || get16(at) != FORMAT_PCM || get16(at + 14) != 16u) {
        return false;
    }
    f->channels = get16(at + 2);
    f->rate = get32(at + 4);
    return (f->channels == 1u || f->channels == 2u) && f->rate >= 8000u && f->rate <= 192000u;
}

size_t wave_parse(const uint8_t *bytes, size_t n, struct wave_format *f) {
    bool shaped = false;
    *f = (struct wave_format){0};
    if (n < 12u || memcmp(bytes, "RIFF", 4) != 0 || memcmp(bytes + 8, "WAVE", 4) != 0) {
        return 0;
    }
    for (size_t at = 12; at + 8u <= n;) {
        uint32_t size = get32(bytes + at + 4);
        size_t held = n - at - 8u;
        if (memcmp(bytes + at, "fmt ", 4) == 0) {
            shaped = size <= held && take_format(bytes + at + 8, size, f);
        } else if (memcmp(bytes + at, "data", 4) == 0) {
            f->frames = shaped ? (uint32_t)((size < held ? size : held) / (f->channels * 2u)) : 0;
            return shaped ? at + 8u : 0;
        }
        if (size > held) {
            break;
        }
        at += 8u + size + (size & 1u);
    }
    return 0;
}

float wave_band_edge(uint32_t band, uint32_t rate) {
    float top = (float)rate / 2.0f < HIGHEST_HZ ? (float)rate / 2.0f : HIGHEST_HZ;
    return LOWEST_HZ * powf(top / LOWEST_HZ, (float)band / (float)WAVE_BANDS);
}

/* The frames as one channel under a Hann window, in the order the transform wants them (bit-reversed). */
static void windowed(const int16_t *frames, uint32_t channels, float re[WAVE_WINDOW], float im[WAVE_WINDOW]) {
    for (uint32_t i = 0, j = 0; i < WAVE_WINDOW; i++) {
        float sample = channels == 2u ? ((float)frames[2u * i] + (float)frames[2u * i + 1u]) / 2.0f : (float)frames[i];
        uint32_t bit = WAVE_WINDOW >> 1;
        re[j] = sample * (0.5f - 0.5f * cosf(2.0f * PI * (float)i / (float)(WAVE_WINDOW - 1u)));
        im[j] = 0.0f;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j |= bit;
    }
}

/* One stage of the transform: pairs `half` apart turned by the stage's angle. */
static void butterflies(float re[WAVE_WINDOW], float im[WAVE_WINDOW], uint32_t half) {
    for (uint32_t k = 0; k < half; k++) {
        float angle = -PI * (float)k / (float)half, c = cosf(angle), s = sinf(angle);
        for (uint32_t a = k; a < WAVE_WINDOW; a += 2u * half) {
            uint32_t b = a + half;
            float tr = re[b] * c - im[b] * s, ti = re[b] * s + im[b] * c;
            re[b] = re[a] - tr, im[b] = im[a] - ti;
            re[a] += tr, im[a] += ti;
        }
    }
}

/* The loudest of the transform's bins that band `band` covers (one at least), as 0 to 1 over FLOOR_DB. */
static float band_level(const float re[WAVE_WINDOW], const float im[WAVE_WINDOW], uint32_t band, uint32_t rate) {
    uint32_t from = (uint32_t)(wave_band_edge(band, rate) * (float)WAVE_WINDOW / (float)rate);
    uint32_t to = (uint32_t)(wave_band_edge(band + 1u, rate) * (float)WAVE_WINDOW / (float)rate);
    float most = 0.0f, db;
    from = from < 1u ? 1u : from;
    to = to <= from ? from + 1u : to;
    for (uint32_t bin = from; bin < to && bin < WAVE_WINDOW / 2u; bin++) {
        float power = re[bin] * re[bin] + im[bin] * im[bin];
        most = power > most ? power : most;
    }
    db = 10.0f * log10f(most / (8192.0f * 8192.0f * (float)WAVE_WINDOW * (float)WAVE_WINDOW) + 1e-12f); /* a full-scale tone: 32768 * N / 4 */
    return db <= -FLOOR_DB ? 0.0f : db >= 0.0f ? 1.0f : (db + FLOOR_DB) / FLOOR_DB;
}

void wave_spectrum(const int16_t *frames, uint32_t channels, uint32_t rate, float bands[WAVE_BANDS]) {
    static float re[WAVE_WINDOW], im[WAVE_WINDOW]; /* one caller at a time: the window's thread */
    windowed(frames, channels, re, im);
    for (uint32_t half = 1; half < WAVE_WINDOW; half *= 2u) {
        butterflies(re, im, half);
    }
    for (uint32_t b = 0; b < WAVE_BANDS; b++) {
        bands[b] = rate != 0 ? band_level(re, im, b, rate) : 0.0f;
    }
}

void wave_clock(uint64_t frames, uint32_t rate, char out[WAVE_CLOCK]) {
    uint64_t tenths = rate != 0 ? frames * 10u / rate : 0;
    snprintf(out, WAVE_CLOCK, "%u:%02u.%u", (unsigned)(tenths / 600u % 1000u), (unsigned)(tenths / 10u % 60u), (unsigned)(tenths % 10u));
}

void wave_file_name(const struct tm *when, char out[WAVE_NAME]) {
    snprintf(out, WAVE_NAME, "recording-%04u%02u%02u-%02u%02u%02u.wav", (unsigned)(when->tm_year + 1900) % 10000u,
             (unsigned)(when->tm_mon + 1) % 100u, (unsigned)when->tm_mday % 100u, (unsigned)when->tm_hour % 100u,
             (unsigned)when->tm_min % 100u, (unsigned)when->tm_sec % 100u);
}
