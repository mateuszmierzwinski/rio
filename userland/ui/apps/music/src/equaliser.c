#include "equaliser.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265358979323846

static const struct equaliser_preset presets[EQUALISER_PRESETS] = {
    {"Flat", {true, 0.0f, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}}},
    {"Bass", {true, -4.0f, {8, 7, 5, 3, 1, 0, 0, 0, 0, 0}}},
    {"Treble", {true, -4.0f, {0, 0, 0, 0, 0, 1, 3, 5, 7, 8}}},
    {"Vocal", {true, -3.0f, {-3, -2, -1, 1, 4, 5, 4, 2, 0, -1}}},
    {"Loudness", {true, -5.0f, {7, 5, 2, 0, -1, -1, 0, 2, 5, 6}}},
};

double equaliser_centre(uint32_t band) {
    return band < EQUALISER_BANDS ? 31.25 * (double)(1u << band) : 0.0;
}

float equaliser_clamp_db(float db) {
    if (!(db == db)) {
        return 0.0f;
    }
    return db > EQUALISER_DB_MAX ? EQUALISER_DB_MAX : db < -EQUALISER_DB_MAX ? -EQUALISER_DB_MAX : db;
}

/* The cookbook's peaking section for `db` at `hz`, at `rate` frames a second. */
static struct equaliser_section peaking(double hz, double db, double rate) {
    double a = pow(10.0, db / 40.0), w = 2.0 * PI * hz / rate;
    double alpha = sin(w) / (2.0 * EQUALISER_Q), a0 = 1.0 + alpha / a;
    return (struct equaliser_section){.b0 = (1.0 + alpha * a) / a0,
                                      .b1 = -2.0 * cos(w) / a0,
                                      .b2 = (1.0 - alpha * a) / a0,
                                      .a1 = -2.0 * cos(w) / a0,
                                      .a2 = (1.0 - alpha / a) / a0,
                                      .active = true};
}

/* Whether `band` has a filter at all with these settings and this rate. */
static bool band_is_filtered(const struct equaliser *e, uint32_t band) {
    return e->set.band_db[band] != 0.0f && e->rate != 0 && equaliser_centre(band) < EQUALISER_NYQUIST_SHARE * (double)e->rate;
}

/* Every section and the preamp's factor from the settings and the rate. */
static void work_out_the_coefficients(struct equaliser *e) {
    e->preamp = pow(10.0, (double)e->set.preamp_db / 20.0);
    for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
        e->section[b] = band_is_filtered(e, b) ? peaking(equaliser_centre(b), (double)e->set.band_db[b], (double)e->rate)
                                               : (struct equaliser_section){.active = false};
    }
}

void equaliser_reset(struct equaliser *e) {
    memset(e->state, 0, sizeof e->state);
}

void equaliser_init(struct equaliser *e, uint32_t rate) {
    memset(e, 0, sizeof *e);
    e->set.on = true;
    e->rate = rate;
    work_out_the_coefficients(e);
}

void equaliser_apply(struct equaliser *e, const struct equaliser_settings *set) {
    e->set.on = set->on;
    e->set.preamp_db = equaliser_clamp_db(set->preamp_db);
    for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
        e->set.band_db[b] = equaliser_clamp_db(set->band_db[b]);
    }
    work_out_the_coefficients(e);
}

void equaliser_set_band(struct equaliser *e, uint32_t band, float db) {
    if (band < EQUALISER_BANDS) {
        e->set.band_db[band] = equaliser_clamp_db(db);
        work_out_the_coefficients(e);
    }
}

void equaliser_set_preamp(struct equaliser *e, float db) {
    e->set.preamp_db = equaliser_clamp_db(db);
    work_out_the_coefficients(e);
}

void equaliser_set_on(struct equaliser *e, bool on) {
    e->set.on = on;
}

void equaliser_set_rate(struct equaliser *e, uint32_t rate) {
    e->rate = rate;
    work_out_the_coefficients(e);
    equaliser_reset(e);
}

/* Whether the samples would come out as they went in: then they are not touched. */
static bool changes_nothing(const struct equaliser *e) {
    bool filtered = false;
    for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
        filtered = filtered || e->section[b].active;
    }
    return !e->set.on || (!filtered && e->set.preamp_db == 0.0f);
}

/* One sample of one channel through the preamp and every active section
 * (transposed direct form II: two delays a section). */
static double through_the_sections(struct equaliser *e, uint32_t channel, double x) {
    x *= e->preamp;
    for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
        const struct equaliser_section *s = &e->section[b];
        double *z = e->state[b][channel], y;
        if (!s->active) {
            continue;
        }
        y = s->b0 * x + z[0];
        z[0] = s->b1 * x - s->a1 * y + z[1];
        z[1] = s->b2 * x - s->a2 * y;
        x = y;
    }
    return x;
}

static int16_t saturated(double sample) {
    double rounded = nearbyint(sample);
    return rounded > 32767.0 ? INT16_MAX : rounded < -32768.0 ? INT16_MIN : (int16_t)rounded;
}

void equaliser_process(struct equaliser *e, int16_t *frames, size_t n) {
    if (changes_nothing(e)) {
        return;
    }
    for (size_t i = 0; i < 2u * n; i++) {
        frames[i] = saturated(through_the_sections(e, (uint32_t)(i & 1u), (double)frames[i]));
    }
}

/* A float sample kept inside full scale; what is not a number is silence. */
static float inside_full_scale(double sample) {
    if (!(sample == sample)) {
        return 0.0f;
    }
    return sample > 1.0 ? 1.0f : sample < -1.0 ? -1.0f : (float)sample;
}

void equaliser_process_float(struct equaliser *e, float *frames, size_t n) {
    bool untouched = changes_nothing(e);
    for (size_t i = 0; i < 2u * n; i++) {
        double in = (double)inside_full_scale((double)frames[i]);
        frames[i] = untouched ? (float)in : inside_full_scale(through_the_sections(e, (uint32_t)(i & 1u), in));
    }
}

const struct equaliser_preset *equaliser_preset(uint32_t index) {
    return index < EQUALISER_PRESETS ? &presets[index] : NULL;
}
