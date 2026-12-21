/* resample — a stream's rate to its device's (plan E3.2).
 *
 * Polyphase, windowed sinc: the ratio is reduced to up/down (44.1 to 48 kHz is
 * 160/147), and each of the `up` phases has `taps` taps of a Kaiser-windowed
 * sinc cut off below the lower of the two Nyquists, normalised so that DC
 * passes at 1. 64 taps, times the factor the rate goes down by (up to 256), so
 * that the transition band is as narrow at the output when it does: 48 to 16 kHz
 * takes 192. It runs on a stream's blocks as they come, keeping the last taps'
 * inputs between calls, so blocks join with no seam, and delays by taps / 2
 * input frames. Equal rates pass through untouched. */
#ifndef SOUNDD_RESAMPLE_H
#define SOUNDD_RESAMPLE_H

#include <stddef.h>
#include <stdint.h>

#define RESAMPLE_TAPS_BASE 64u
#define RESAMPLE_TAPS_MAX 256u
#define RESAMPLE_CHANNELS_MAX 2u
#define RESAMPLE_UP_MAX 1024u    /* phases: 160 for 44.1 to 48 kHz */
#define RESAMPLE_RATE_MAX 384000u

struct resampler {
    uint32_t up, down; /* out / in, reduced */
    uint32_t channels;
    uint32_t taps;     /* a phase's */
    uint32_t phase;    /* the next output's place past the newest input, in 1/up */
    uint32_t newest;   /* where the newest input is in `history` */
    const float *coeffs; /* up x taps, phase by phase: the cache's, or owned */
    float *owned;        /* coeffs when not cached (freed with the resampler) */
    /* Each input twice, `taps` apart, so that the last taps always lie in a
     * row: [channel][2 x taps]. */
    float history[RESAMPLE_CHANNELS_MAX][2u * RESAMPLE_TAPS_MAX];
};

/* 0, or -1 for rates of 0 or past RESAMPLE_RATE_MAX, more channels than
 * RESAMPLE_CHANNELS_MAX, a ratio needing more than RESAMPLE_UP_MAX phases, or
 * no memory.
 *
 * **A filter is designed once and kept**, for every resampler of the same
 * ratio: the design (thousands of windowed-sinc taps) took 64 ms on the U74,
 * six periods, and a stream starting at 44.1 kHz cost the jack two underruns
 * (soundd, 2026-12-21). The cache holds RESAMPLE_DESIGNS designs; past that a
 * resampler designs its own. Not thread-safe: soundd's engine is one thread. */
int resampler_init(struct resampler *r, uint32_t in_rate, uint32_t out_rate, uint32_t channels);

#define RESAMPLE_DESIGNS 8u

/* Designs (and keeps) the filter for a ratio now: called before the device
 * starts, for the rates programs use, so none is designed in a period. 0, or
 * -1 as resampler_init. */
int resampler_prepare(uint32_t in_rate, uint32_t out_rate);
void resampler_free(struct resampler *r);

/* The most frames `in_frames` input frames can make. */
size_t resampler_out_max(const struct resampler *r, size_t in_frames);

/* Takes every input frame and writes the outputs they make, at most out_cap
 * (resampler_out_max of in_frames is always enough); returns how many. */
size_t resampler_run(struct resampler *r, const float *in, size_t in_frames, float *out, size_t out_cap);

#endif
