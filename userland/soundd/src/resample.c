#include "resample.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define KAISER_BETA 8.6       /* about 90 dB down outside the pass band */
#define CUTOFF_MARGIN 0.92    /* the pass band ends below Nyquist, for the window's skirt */
#define PI 3.14159265358979323846

static uint32_t gcd(uint32_t a, uint32_t b) {
    while (b != 0) {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/* The zeroth-order modified Bessel function, by its series: the Kaiser window's. */
static double bessel_i0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 32; k++) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }
    return sum;
}

/* The filter at a distance of `x` input frames from its centre. */
static double windowed_sinc(double x, double cutoff, uint32_t taps) {
    double half = taps / 2.0, ratio = x / half;
    double sinc = x == 0.0 ? 1.0 : sin(PI * cutoff * x) / (PI * cutoff * x);
    if (ratio <= -1.0 || ratio >= 1.0) {
        return 0.0;
    }
    return cutoff * sinc * bessel_i0(KAISER_BETA * sqrt(1.0 - ratio * ratio)) / bessel_i0(KAISER_BETA);
}

/* Phase p's taps: tap k weighs the input k frames before the newest, and the
 * output lies p/up of a frame after it. Each phase sums to 1. */
static void design_phase(float *taps, uint32_t n, uint32_t p, uint32_t up, double cutoff) {
    double sum = 0.0, w[RESAMPLE_TAPS_MAX];
    for (uint32_t k = 0; k < n; k++) {
        w[k] = windowed_sinc((double)p / up + k - (n / 2.0 - 1.0), cutoff, n);
        sum += w[k];
    }
    for (uint32_t k = 0; k < n; k++) {
        taps[k] = (float)(w[k] / sum);
    }
}

/* 64, times the factor the rate goes down by, rounded up, at most 256. */
static uint32_t taps_for(uint32_t up, uint32_t down) {
    uint64_t factor = up >= down ? 1u : ((uint64_t)down + up - 1u) / up;
    return factor >= RESAMPLE_TAPS_MAX / RESAMPLE_TAPS_BASE ? RESAMPLE_TAPS_MAX : (uint32_t)factor * RESAMPLE_TAPS_BASE;
}

/* A new design for up/down with `taps` taps; NULL without memory. */
static float *design(uint32_t up, uint32_t down, uint32_t taps) {
    double cutoff = (up < down ? (double)up / down : 1.0) * CUTOFF_MARGIN;
    float *c = malloc((size_t)up * taps * sizeof *c);
    if (c == NULL) {
        return NULL;
    }
    for (uint32_t p = 0; p < up; p++) {
        design_phase(c + (size_t)p * taps, taps, p, up, cutoff);
    }
    return c;
}

static struct {
    uint32_t up, down, taps;
    float *coeffs;
} designs[RESAMPLE_DESIGNS];

/* The kept design for the ratio, made and kept now if there is room; NULL
 * when the cache is full (or memory ran out). */
static const float *cached(uint32_t up, uint32_t down, uint32_t taps) {
    for (uint32_t i = 0; i < RESAMPLE_DESIGNS; i++) {
        if (designs[i].coeffs != NULL && designs[i].up == up && designs[i].down == down && designs[i].taps == taps) {
            return designs[i].coeffs;
        }
    }
    for (uint32_t i = 0; i < RESAMPLE_DESIGNS; i++) {
        if (designs[i].coeffs == NULL) {
            designs[i].coeffs = design(up, down, taps);
            designs[i].up = up, designs[i].down = down, designs[i].taps = taps;
            return designs[i].coeffs;
        }
    }
    return NULL;
}

/* The filter for r: the cache's, or one of its own when the cache is full. */
static int take_design(struct resampler *r) {
    r->coeffs = cached(r->up, r->down, r->taps);
    if (r->coeffs == NULL) {
        r->owned = design(r->up, r->down, r->taps);
        r->coeffs = r->owned;
    }
    return r->coeffs != NULL ? 0 : -1;
}

int resampler_init(struct resampler *r, uint32_t in_rate, uint32_t out_rate, uint32_t channels) {
    uint32_t g;
    memset(r, 0, sizeof *r);
    if (in_rate == 0 || out_rate == 0 || in_rate > RESAMPLE_RATE_MAX || out_rate > RESAMPLE_RATE_MAX ||
        channels == 0 || channels > RESAMPLE_CHANNELS_MAX) {
        return -1;
    }
    g = gcd(in_rate, out_rate);
    r->up = out_rate / g;
    r->down = in_rate / g;
    r->channels = channels;
    r->taps = taps_for(r->up, r->down);
    if (r->up > RESAMPLE_UP_MAX) {
        return -1;
    }
    return r->up == r->down ? 0 : take_design(r);
}

int resampler_prepare(uint32_t in_rate, uint32_t out_rate) {
    struct resampler r;
    int rc = resampler_init(&r, in_rate, out_rate, 1);
    resampler_free(&r);
    return rc;
}

void resampler_free(struct resampler *r) {
    free(r->owned);
    r->owned = NULL, r->coeffs = NULL;
}

size_t resampler_out_max(const struct resampler *r, size_t in_frames) {
    if (r->up == r->down) {
        return in_frames;
    }
    return (in_frames * r->up + r->down - 1u) / r->down + 1u;
}

/* One input frame into the history, each channel's sample twice. */
static void push(struct resampler *r, const float *frame) {
    r->newest = (r->newest + 1u) % r->taps;
    for (uint32_t c = 0; c < r->channels; c++) {
        r->history[c][r->newest] = frame[c];
        r->history[c][r->newest + r->taps] = frame[c];
    }
}

/* The taps against the inputs running back from x, in four sums.
 *
 * **Four, measured** (soundd_bench on the board, 2026-12-21): with one sum each
 * multiply-add waits for the one before it, the U74's floating-point add
 * taking several cycles, and 44.1 to 48 kHz cost 5.4% of a core. The taps are
 * always a multiple of 64, so they split evenly. */
static float dot_back(const float *taps, const float *x, uint32_t n) {
    float a0 = 0.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    for (uint32_t k = 0; k < n; k += 4u) {
        a0 += taps[k] * x[-(int)k];
        a1 += taps[k + 1u] * x[-(int)k - 1];
        a2 += taps[k + 2u] * x[-(int)k - 2];
        a3 += taps[k + 3u] * x[-(int)k - 3];
    }
    return (a0 + a1) + (a2 + a3);
}

/* One output frame at the current phase. The taps run back from the newest
 * input, which in the doubled history is a run ending at newest + taps. */
static void emit(const struct resampler *r, float *out) {
    const float *taps = r->coeffs + (size_t)r->phase * r->taps;
    for (uint32_t c = 0; c < r->channels; c++) {
        out[c] = dot_back(taps, &r->history[c][r->newest + r->taps], r->taps);
    }
}

size_t resampler_run(struct resampler *r, const float *in, size_t in_frames, float *out, size_t out_cap) {
    size_t made = 0;
    if (r->up == r->down) {
        made = in_frames < out_cap ? in_frames : out_cap;
        memcpy(out, in, made * r->channels * sizeof *out);
        return made;
    }
    for (size_t i = 0; i < in_frames; i++) {
        push(r, in + i * r->channels);
        for (; r->phase < r->up; r->phase += r->down) {
            if (made < out_cap) { /* past it, outputs are dropped and the timing kept */
                emit(r, out + made * r->channels);
                made++;
            }
        }
        r->phase -= r->up;
    }
    return made;
}
