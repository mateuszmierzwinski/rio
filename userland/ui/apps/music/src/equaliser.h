/* equaliser — the Music player's ten bands (plan E4.15): ten peaking filters
 * an octave apart from 31 Hz to 16 kHz, each lifted or cut by up to 12 dB,
 * and a preamp before them. The filters are the usual second-order sections
 * ("biquads") with the coefficients of Robert Bristow-Johnson's Audio EQ
 * Cookbook, worked out anew whenever a band or the sample rate changes.
 *
 * Pure: it knows samples and nothing of files, threads or the sound server.
 * What comes out never wraps around: a sample past full scale stays at full
 * scale. With every band and the preamp at 0 dB (or switched off) the
 * samples are not touched at all, so flat is bit-exact. */
#ifndef RIO_MUSIC_EQUALISER_H
#define RIO_MUSIC_EQUALISER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EQUALISER_BANDS 10u
#define EQUALISER_DB_MAX 12.0f  /* a band or the preamp, up or down */
#define EQUALISER_Q 1.41        /* each band about an octave wide */
#define EQUALISER_NYQUIST_SHARE 0.45 /* a band centred above this share of the rate is left out: no filter can be made there */
#define EQUALISER_PRESETS 5u

/* What a person sets. */
struct equaliser_settings {
    bool on;
    float preamp_db;
    float band_db[EQUALISER_BANDS];
};

/* One section: y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2. */
struct equaliser_section {
    double b0, b1, b2, a1, a2;
    bool active; /* false: 0 dB, or centred too near half the rate; the samples pass by it */
};

struct equaliser {
    struct equaliser_settings set;
    uint32_t rate;
    double preamp;                                 /* the preamp as a factor */
    struct equaliser_section section[EQUALISER_BANDS];
    double state[EQUALISER_BANDS][2][2];           /* each section's two delays, for the left and the right */
};

struct equaliser_preset {
    const char *name;
    struct equaliser_settings set;
};

/* The centre of `band` in Hz (31.25 doubled each band); 0 for no band. */
double equaliser_centre(uint32_t band);

/* Any number as a setting: NaN is 0, the rest is kept within +-EQUALISER_DB_MAX. */
float equaliser_clamp_db(float db);

/* Switched on, flat, at `rate` frames a second, with nothing remembered. */
void equaliser_init(struct equaliser *e, uint32_t rate);

/* All of a person's settings at once (each clamped); the filters remember
 * what they were playing, so a change is heard without a click. */
void equaliser_apply(struct equaliser *e, const struct equaliser_settings *set);

void equaliser_set_band(struct equaliser *e, uint32_t band, float db);
void equaliser_set_preamp(struct equaliser *e, float db);
void equaliser_set_on(struct equaliser *e, bool on);

/* Another sample rate: the coefficients made again, the memory cleared. */
void equaliser_set_rate(struct equaliser *e, uint32_t rate);

/* What the filters remember of the sound before is forgotten: between two
 * tracks, and after a seek. */
void equaliser_reset(struct equaliser *e);

/* `n` frames of interleaved 16-bit stereo, in place. */
void equaliser_process(struct equaliser *e, int16_t *frames, size_t n);

/* The same over floats (full scale is +-1): what is not a number becomes
 * silence, and nothing leaves +-1. */
void equaliser_process_float(struct equaliser *e, float *frames, size_t n);

/* Preset `index` (Flat first), or NULL past the last. */
const struct equaliser_preset *equaliser_preset(uint32_t index);

#endif
