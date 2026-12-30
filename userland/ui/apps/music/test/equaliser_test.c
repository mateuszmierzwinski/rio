/* equaliser: flat is bit-exact, a band lifts and cuts its own pitch and leaves
 * a far one alone, nothing wraps around, the memory is cleared, both rates. */
#include "equaliser.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

#define SECOND 48000u

static int16_t sound[2u * SECOND];

/* A second of a sine at `hz`, the same left and right, at `level` of full scale. */
static void tone(double hz, double rate, double level) {
    for (uint32_t i = 0; i < SECOND; i++) {
        int16_t v = (int16_t)(level * 32767.0 * sin(2.0 * 3.14159265358979 * hz * (double)i / rate));
        sound[2u * i] = v, sound[2u * i + 1u] = v;
    }
}

/* The loudness of the second half of the second (the filter has settled), of one channel. */
static double rms(uint32_t channel) {
    double sum = 0.0;
    for (uint32_t i = SECOND / 2u; i < SECOND; i++) {
        sum += (double)sound[2u * i + channel] * (double)sound[2u * i + channel];
    }
    return sqrt(sum / (double)(SECOND / 2u));
}

/* By how many dB a tone at `hz` comes out louder with `band` set to `db`, at `rate`. */
static double gain_db(uint32_t rate, uint32_t band, float db, double hz) {
    struct equaliser e;
    double before;
    equaliser_init(&e, rate);
    equaliser_set_band(&e, band, db);
    tone(hz, (double)rate, 0.1);
    before = rms(0);
    equaliser_process(&e, sound, SECOND);
    CHECK(fabs(rms(0) - rms(1)) < 1.0); /* left and right alike */
    return 20.0 * log10(rms(0) / before);
}

static void test_flat_is_bit_exact(void) {
    static int16_t kept[2u * SECOND];
    struct equaliser e;
    equaliser_init(&e, 44100);
    tone(997.0, 44100.0, 0.9);
    memcpy(kept, sound, sizeof kept);
    equaliser_process(&e, sound, SECOND);
    CHECK(memcmp(kept, sound, sizeof kept) == 0);
    equaliser_set_band(&e, 3, 9.0f); /* set, but switched off */
    equaliser_set_on(&e, false);
    equaliser_process(&e, sound, SECOND);
    CHECK(memcmp(kept, sound, sizeof kept) == 0);
    equaliser_set_on(&e, true);
    equaliser_process(&e, sound, SECOND);
    CHECK(memcmp(kept, sound, sizeof kept) != 0);
}

static void test_a_band_lifts_and_cuts_its_own_pitch(uint32_t rate) {
    double up = gain_db(rate, 5, 12.0f, 1000.0), down = gain_db(rate, 5, -12.0f, 1000.0);
    CHECK(up > 11.5 && up < 12.5);
    CHECK(down < -11.5 && down > -12.5);
    CHECK(fabs(gain_db(rate, 5, 12.0f, 62.5)) < 0.5);  /* four octaves under */
    CHECK(fabs(gain_db(rate, 5, -12.0f, 16000.0)) < 0.5); /* four octaves over */
    CHECK(gain_db(rate, 0, 12.0f, 31.25) > 11.0);
    CHECK(gain_db(rate, 9, 12.0f, 16000.0) > 11.0);
}

static void test_the_preamp(void) {
    struct equaliser e;
    double before;
    equaliser_init(&e, 48000);
    equaliser_set_preamp(&e, -6.0f);
    tone(440.0, 48000.0, 0.5);
    before = rms(0);
    equaliser_process(&e, sound, SECOND);
    CHECK(fabs(20.0 * log10(rms(0) / before) + 6.0) < 0.1);
}

/* How often the sound changes sign: a wrapped sample would add changes. */
static uint32_t sign_changes(void) {
    uint32_t changes = 0;
    for (uint32_t i = 1; i < SECOND; i++) {
        changes += (sound[2u * i] < 0) != (sound[2u * i - 2u] < 0) ? 1u : 0u;
    }
    return changes;
}

static void test_extremes_never_wrap(void) {
    struct equaliser e;
    struct equaliser_settings all = {.on = true, .preamp_db = 99.0f};
    for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
        all.band_db[b] = 99.0f; /* taken as +12 */
    }
    equaliser_init(&e, 48000);
    equaliser_apply(&e, &all);
    CHECK(e.set.preamp_db == EQUALISER_DB_MAX && e.set.band_db[9] == EQUALISER_DB_MAX);
    tone(100.0, 48000.0, 1.0);
    equaliser_process(&e, sound, SECOND);
    CHECK(sign_changes() >= 198u && sign_changes() <= 202u); /* still a 100 Hz wave, flat-topped */
    CHECK(sound[2u * 120u] == INT16_MAX && sound[2u * 360u] == INT16_MIN); /* a quarter and three quarters of a wave in */
    for (uint32_t i = 0; i < 2u * SECOND; i++) {
        sound[i] = (i / 2u) % 7u < 3u ? INT16_MIN : INT16_MAX; /* a full-scale rattle */
    }
    equaliser_process(&e, sound, SECOND);
    CHECK(sound[0] == INT16_MIN && sound[6] == INT16_MAX);
}

static void test_reset_forgets_the_track_before(void) {
    struct equaliser e;
    int16_t silence[64] = {0}, fresh[64] = {0};
    equaliser_init(&e, 44100);
    equaliser_set_band(&e, 0, 12.0f);
    tone(31.25, 44100.0, 0.9);
    equaliser_process(&e, sound, SECOND);
    equaliser_process(&e, silence, 32);
    CHECK(memcmp(silence, fresh, sizeof fresh) != 0); /* the filter still rings */
    memset(silence, 0, sizeof silence);
    equaliser_reset(&e);
    equaliser_process(&e, silence, 32);
    CHECK(memcmp(silence, fresh, sizeof fresh) == 0);
}

static void test_a_rate_too_low_for_a_band(void) {
    CHECK(fabs(gain_db(22050, 9, 12.0f, 5000.0)) < 0.01); /* 16 kHz at 22.05 kHz: no filter */
}

static void test_no_rate_no_filter(void) {
    static int16_t kept[2u * SECOND];
    struct equaliser e;
    equaliser_init(&e, 0);
    equaliser_set_band(&e, 4, 12.0f);
    tone(500.0, 48000.0, 0.5);
    memcpy(kept, sound, sizeof kept);
    equaliser_process(&e, sound, SECOND);
    CHECK(memcmp(kept, sound, sizeof kept) == 0);
    equaliser_set_rate(&e, 48000); /* and with one, the band is heard */
    equaliser_process(&e, sound, SECOND);
    CHECK(memcmp(kept, sound, sizeof kept) != 0);
}

static void test_nothing_and_nonsense(void) {
    struct equaliser e;
    int16_t one[2] = {1234, -1234};
    equaliser_init(&e, 48000);
    equaliser_set_band(&e, 2, 12.0f);
    equaliser_set_band(&e, EQUALISER_BANDS, 12.0f); /* no such band */
    equaliser_process(&e, one, 0);
    CHECK(one[0] == 1234 && one[1] == -1234);
    equaliser_process(&e, NULL, 0);
    CHECK(equaliser_clamp_db(NAN) == 0.0f && equaliser_clamp_db(-40.0f) == -EQUALISER_DB_MAX);
    CHECK(equaliser_centre(0) == 31.25 && equaliser_centre(9) == 16000.0 && equaliser_centre(10) == 0.0);
}

static void test_floats_stay_inside_full_scale(void) {
    struct equaliser e;
    float f[8] = {1.0f, -1.0f, NAN, INFINITY, 0.5f, -0.5f, 3.0f, -3.0f}, flat[4] = {0.25f, -0.25f, 0.125f, 1.0f};
    equaliser_init(&e, 48000);
    equaliser_process_float(&e, flat, 2);
    CHECK(flat[0] == 0.25f && flat[1] == -0.25f && flat[2] == 0.125f && flat[3] == 1.0f);
    equaliser_set_preamp(&e, 12.0f);
    equaliser_set_band(&e, 9, 12.0f);
    equaliser_process_float(&e, f, 4);
    for (uint32_t i = 0; i < 8; i++) {
        CHECK(f[i] >= -1.0f && f[i] <= 1.0f);
    }
    equaliser_process_float(&e, f, 0);
}

static void test_presets(void) {
    CHECK(strcmp(equaliser_preset(0)->name, "Flat") == 0 && equaliser_preset(EQUALISER_PRESETS) == NULL);
    for (uint32_t p = 0; p < EQUALISER_PRESETS; p++) {
        const struct equaliser_settings *s = &equaliser_preset(p)->set;
        CHECK(s->on && s->preamp_db == equaliser_clamp_db(s->preamp_db));
        for (uint32_t b = 0; b < EQUALISER_BANDS; b++) {
            CHECK(s->band_db[b] == equaliser_clamp_db(s->band_db[b]));
        }
    }
}

int main(void) {
    test_flat_is_bit_exact();
    test_a_band_lifts_and_cuts_its_own_pitch(44100);
    test_a_band_lifts_and_cuts_its_own_pitch(48000);
    test_the_preamp();
    test_extremes_never_wrap();
    test_reset_forgets_the_track_before();
    test_a_rate_too_low_for_a_band();
    test_no_rate_no_filter();
    test_nothing_and_nonsense();
    test_floats_stay_inside_full_scale();
    test_presets();
    return failures != 0;
}
