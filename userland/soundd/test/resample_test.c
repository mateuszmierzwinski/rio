#include "resample.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

#define PI 3.14159265358979323846

static float *tone(uint32_t rate, double hz, size_t frames, uint32_t channels) {
    float *buf = malloc(frames * channels * sizeof *buf);
    for (size_t i = 0; i < frames; i++) {
        for (uint32_t c = 0; c < channels; c++) {
            buf[i * channels + c] = (float)(0.5 * sin(2.0 * PI * hz * (double)i / rate));
        }
    }
    return buf;
}

/* The part of x (one channel of n frames) that is not a sine at hz, relative
 * to the sine, in dB: a least-squares fit of sin and cos, and what is left. */
static double residual_db(const float *x, size_t n, uint32_t stride, uint32_t rate, double hz) {
    double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0, a, b, fit = 0, left = 0;
    for (size_t i = 0; i < n; i++) {
        double s = sin(2.0 * PI * hz * (double)i / rate), c = cos(2.0 * PI * hz * (double)i / rate);
        ss += s * s, cc += c * c, sc += s * c, xs += x[i * stride] * s, xc += x[i * stride] * c;
    }
    a = (xs * cc - xc * sc) / (ss * cc - sc * sc);
    b = (xc * ss - xs * sc) / (ss * cc - sc * sc);
    for (size_t i = 0; i < n; i++) {
        double y = a * sin(2.0 * PI * hz * (double)i / rate) + b * cos(2.0 * PI * hz * (double)i / rate);
        fit += y * y, left += (x[i * stride] - y) * (x[i * stride] - y);
    }
    return 10.0 * log10(left / fit);
}

static void test_bad_requests_are_refused(void) {
    struct resampler r;
    CHECK(resampler_init(&r, 0, 48000, 2) == -1);
    CHECK(resampler_init(&r, 44100, 0, 2) == -1);
    CHECK(resampler_init(&r, 44100, 48000, 0) == -1);
    CHECK(resampler_init(&r, 44100, 48000, 3) == -1);
    CHECK(resampler_init(&r, 48000, 47999, 2) == -1); /* 47999 phases */
    CHECK(resampler_init(&r, 44100, RESAMPLE_RATE_MAX + 1u, 2) == -1);
    CHECK(resampler_init(&r, 0xffffffffu, 48000, 2) == -1);
}

static void test_equal_rates_pass_through(void) {
    struct resampler r;
    float in[8] = {1, 2, 3, 4, 5, 6, 7, 8}, out[8] = {0};
    CHECK(resampler_init(&r, 48000, 48000, 2) == 0);
    CHECK(resampler_run(&r, in, 4, out, 4) == 4 && memcmp(in, out, sizeof in) == 0);
    resampler_free(&r);
}

/* A second of 1 kHz at 44.1 kHz becomes about a second at 48 kHz, and what
 * comes out (past the filter's start) is that tone and nothing else to within
 * -70 dB. */
static void test_a_tone_from_44100_to_48000_stays_clean(void) {
    struct resampler r;
    float *in = tone(44100, 1000.0, 44100, 2), *out;
    size_t made;
    CHECK(resampler_init(&r, 44100, 48000, 2) == 0);
    out = malloc(resampler_out_max(&r, 44100) * 2 * sizeof *out);
    made = resampler_run(&r, in, 44100, out, resampler_out_max(&r, 44100));
    CHECK(made >= 47999 && made <= 48001);
    CHECK(residual_db(out + 2 * 1000, 40000, 2, 48000, 1000.0) < -70.0);
    CHECK(residual_db(out + 2 * 1000 + 1, 40000, 2, 48000, 1000.0) < -70.0);
    free(in), free(out), resampler_free(&r);
}

/* Fed in odd-sized blocks, it makes exactly what it makes fed all at once. */
static void test_blocks_join_with_no_seam(void) {
    struct resampler whole, parts;
    float *in = tone(44100, 440.0, 10000, 2), *a, *b;
    size_t n_a, n_b = 0, at = 0, step = 1;
    CHECK(resampler_init(&whole, 44100, 48000, 2) == 0 && resampler_init(&parts, 44100, 48000, 2) == 0);
    a = calloc(20000, sizeof *a), b = calloc(20000, sizeof *b);
    n_a = resampler_run(&whole, in, 10000, a, 10000);
    while (at < 10000) {
        size_t take = at + step > 10000 ? 10000 - at : step;
        n_b += resampler_run(&parts, in + 2 * at, take, b + 2 * n_b, 10000 - n_b);
        at += take, step = step * 7 % 997 + 1;
    }
    CHECK(n_a == n_b && memcmp(a, b, n_a * 2 * sizeof *a) == 0);
    free(in), free(a), free(b), resampler_free(&whole), resampler_free(&parts);
}

static void test_dc_passes_at_one(void) {
    struct resampler r;
    float in[2000], out[4000];
    size_t made;
    for (int i = 0; i < 2000; i++) {
        in[i] = 0.25f;
    }
    CHECK(resampler_init(&r, 44100, 48000, 1) == 0);
    made = resampler_run(&r, in, 2000, out, 4000);
    CHECK(made > 100 && fabsf(out[made - 1] - 0.25f) < 1e-5f && fabsf(out[made / 2] - 0.25f) < 1e-5f);
    resampler_free(&r);
}

/* Down to 16 kHz, a 10 kHz tone is past the new Nyquist: it must be filtered
 * out, not folded back as a 6 kHz alias. */
static void test_what_cannot_be_kept_is_not_aliased(void) {
    struct resampler r;
    float *in = tone(48000, 10000.0, 48000, 1), out[17000];
    size_t made;
    double energy = 0;
    CHECK(resampler_init(&r, 48000, 16000, 1) == 0);
    made = resampler_run(&r, in, 48000, out, 17000);
    for (size_t i = 1000; i < made; i++) {
        energy += out[i] * out[i];
    }
    CHECK(10.0 * log10(energy / (made - 1000) / 0.125) < -60.0); /* 0.125: the tone's mean square */
    free(in), resampler_free(&r);
}

/* 96 to 48 kHz, as content made at 96 kHz is played: 30 kHz would fold back
 * to 18 kHz, audible, and must not. */
static void test_96_to_48_keeps_ultrasound_out(void) {
    struct resampler r;
    float *in = tone(96000, 30000.0, 96000, 1), out[50000];
    size_t made;
    double energy = 0;
    CHECK(resampler_init(&r, 96000, 48000, 1) == 0 && r.taps == 128u);
    made = resampler_run(&r, in, 96000, out, 50000);
    for (size_t i = 1000; i < made; i++) {
        energy += out[i] * out[i];
    }
    CHECK(made >= 47999 && 10.0 * log10(energy / (made - 1000) / 0.125) < -60.0);
    free(in), resampler_free(&r);
}

/* One design for every resampler of a ratio; a prepared ratio is ready. */
static void test_designs_are_shared(void) {
    struct resampler a, b, c;
    CHECK(resampler_prepare(32000, 48000) == 0);
    CHECK(resampler_init(&a, 32000, 48000, 2) == 0 && resampler_init(&b, 32000, 48000, 1) == 0);
    CHECK(a.coeffs == b.coeffs && a.owned == NULL);
    CHECK(resampler_init(&c, 22050, 48000, 2) == 0 && c.coeffs != a.coeffs);
    resampler_free(&a), resampler_free(&b), resampler_free(&c);
    CHECK(resampler_init(&a, 32000, 48000, 2) == 0 && a.coeffs != NULL); /* still kept after the frees */
    resampler_free(&a);
    CHECK(resampler_prepare(0, 48000) == -1);
}

int main(void) {
    RUN(test_bad_requests_are_refused);
    RUN(test_equal_rates_pass_through);
    RUN(test_a_tone_from_44100_to_48000_stays_clean);
    RUN(test_blocks_join_with_no_seam);
    RUN(test_dc_passes_at_one);
    RUN(test_what_cannot_be_kept_is_not_aliased);
    RUN(test_96_to_48_keeps_ultrasound_out);
    RUN(test_designs_are_shared);
    return check_failures != 0;
}
