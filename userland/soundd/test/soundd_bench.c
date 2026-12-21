/* soundd_bench — what each part of the server costs, per second of audio
 * (plan E3.2; the utilities' benchmarks, Rule 18.2). Run on the board to know
 * the budget of a 10 ms period on the U74:
 *
 *   s16 in, resample 44.1 -> 48 kHz, mix of two streams, the AudioLogic
 *   stage (matrix_surround), s16 out
 *
 * Each over 10 s of stereo in 480-frame periods; the time per second of audio,
 * and that as a share of one core. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "frames.h"
#include "mix.h"
#include "resample.h"
#include "stage.h"
#include "stage_audiologic.h"

#define PERIOD 480u
#define SECONDS 10u
#define PERIODS (SECONDS * 48000u / PERIOD)

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void report(const char *what, double seconds) {
    printf("%-34s %8.3f ms per second of audio = %6.2f%% of one core\n", what, seconds * 1000.0 / SECONDS,
           seconds * 100.0 / SECONDS);
}

static float buf_a[2 * PERIOD], buf_b[2 * PERIOD], acc[2 * PERIOD], in44[2 * 1024], out48[2 * 1024];
static int16_t s16[2 * PERIOD];

static void bench_conversions(void) {
    double t = now();
    for (uint32_t i = 0; i < PERIODS; i++) {
        frames_from_s16(s16, buf_a, 2 * PERIOD);
        frames_to_s16(buf_a, s16, 2 * PERIOD);
    }
    report("s16 in and out", now() - t);
}

static void bench_mix(void) {
    double t = now();
    for (uint32_t i = 0; i < PERIODS; i++) {
        mix_clear(acc, 2 * PERIOD);
        mix_add(acc, buf_a, 2 * PERIOD, 0.8f);
        mix_add(acc, buf_b, 2 * PERIOD, 0.5f);
    }
    report("mix of two streams", now() - t);
}

/* 441 frames at 44.1 kHz make about 480 at 48: one period's worth. */
static void bench_resample(void) {
    struct resampler r;
    double t;
    if (resampler_init(&r, 44100, 48000, 2) != 0) {
        return;
    }
    t = now();
    for (uint32_t i = 0; i < PERIODS; i++) {
        (void)resampler_run(&r, in44, 441, out48, 1024);
    }
    report("resample 44.1 -> 48 kHz (64 taps)", now() - t);
    resampler_free(&r);
}

static void bench_audiologic(const char *algorithm) {
    struct soundd_stage s;
    char label[64];
    double t;
    if (stage_audiologic_create(algorithm, &s) != 0 || s.configure(s.self, 48000, 2) != 0) {
        return;
    }
    t = now();
    for (uint32_t i = 0; i < PERIODS; i++) {
        s.process(s.self, acc, PERIOD);
    }
    snprintf(label, sizeof label, "AudioLogic %s", algorithm);
    report(label, now() - t);
    s.destroy(s.self);
}

static void fill(void) {
    for (uint32_t i = 0; i < 2 * PERIOD; i++) {
        s16[i] = (int16_t)(i * 37 % 20000 - 10000);
        buf_a[i] = (float)(i % 97) / 97.0f - 0.5f;
        buf_b[i] = (float)(i % 89) / 89.0f - 0.5f;
        acc[i] = 0.25f * (buf_a[i] + buf_b[i]);
    }
    for (uint32_t i = 0; i < 2 * 1024; i++) {
        in44[i] = (float)(i % 101) / 101.0f - 0.5f;
    }
}

int main(int argc, char **argv) {
    fill();
    bench_conversions();
    bench_mix();
    bench_resample();
    bench_audiologic(argc > 1 ? argv[1] : "matrix_surround");
    return 0;
}
