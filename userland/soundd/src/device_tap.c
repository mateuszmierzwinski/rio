#include "device_tap.h"

#include <stdlib.h>
#include <string.h>

#define WAV_HEADER 44u

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

/* A canonical 44-byte header for s16 stereo at `rate` holding `frames`. */
static void wav_header(uint8_t h[WAV_HEADER], uint32_t rate, uint64_t frames) {
    uint64_t data = frames * 4u;
    uint32_t bytes = data > 0xffffffffu - 36u ? 0xffffffffu - 36u : (uint32_t)data;
    memcpy(h, "RIFF", 4), put32(h + 4, 36u + bytes), memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16u), h[20] = 1, h[21] = 0, h[22] = 2, h[23] = 0; /* PCM, stereo */
    put32(h + 24, rate), put32(h + 28, rate * 4u), h[32] = 4, h[33] = 0, h[34] = 16, h[35] = 0;
    memcpy(h + 36, "data", 4), put32(h + 40, bytes);
}

/* The period handed out last: complete now, copied while there is room. */
static void keep_pending(struct device_tap *t) {
    uint64_t n = t->inner.period_frames;
    if (t->has_pending && t->frames + n <= t->capacity) {
        memcpy(t->memory + t->frames * 2u, t->inner.period(t->inner.self, t->pending), (size_t)n * 4u);
        t->frames += n;
    }
    t->has_pending = false;
}

static int16_t *tap_period(void *self, uint64_t index) {
    struct device_tap *t = self;
    keep_pending(t);
    t->pending = index, t->has_pending = true;
    return t->inner.period(t->inner.self, index);
}

static int tap_start(void *self) {
    struct device_tap *t = self;
    return t->inner.start(t->inner.self);
}

static int64_t tap_wait(void *self) {
    struct device_tap *t = self;
    return t->inner.wait(t->inner.self);
}

static void tap_stop(void *self) {
    struct device_tap *t = self;
    t->inner.stop(t->inner.self);
}

int device_tap_open(struct device_tap *t, const struct soundd_device *inner, const char *path) {
    memset(t, 0, sizeof *t);
    t->inner = *inner;
    t->capacity = (uint64_t)inner->rate * DEVICE_TAP_SECONDS_MAX;
    t->memory = malloc((size_t)t->capacity * 4u);
    t->file = t->memory != NULL ? fopen(path, "wb") : NULL;
    if (t->file == NULL) {
        free(t->memory);
        t->memory = NULL;
        return -1;
    }
    t->outer = *inner;
    t->outer.self = t, t->outer.period = tap_period, t->outer.start = tap_start, t->outer.wait = tap_wait;
    t->outer.stop = tap_stop;
    return 0;
}

void device_tap_close(struct device_tap *t) {
    uint8_t h[WAV_HEADER];
    if (t->file == NULL) {
        return;
    }
    keep_pending(t);
    wav_header(h, t->inner.rate, t->frames);
    fwrite(h, 1, WAV_HEADER, t->file);
    fwrite(t->memory, 4u, (size_t)t->frames, t->file);
    fclose(t->file);
    free(t->memory);
    t->file = NULL, t->memory = NULL;
}
