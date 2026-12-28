#include "engine.h"

#include <stdbool.h>
#include <string.h>

#include "check.h"
#include "source_tone.h"
#include "stage_gain.h"

#define FRAMES 64u
#define PERIODS 4u

/* A device in memory: its ring, and the counts its `wait` hands out in turn. */
struct fake {
    int16_t ring[PERIODS][FRAMES * 2];
    const int64_t *counts;
    uint32_t next, started, stopped;
};

static int16_t *fake_period(void *self, uint64_t index) {
    return ((struct fake *)self)->ring[index % PERIODS];
}
static int fake_start(void *self) {
    ((struct fake *)self)->started++;
    return 0;
}
static int64_t fake_wait(void *self) {
    struct fake *f = self;
    return f->counts[f->next++];
}
static void fake_stop(void *self) {
    ((struct fake *)self)->stopped++;
}

static struct soundd_device device_of(struct fake *f) {
    return (struct soundd_device){f, 48000, FRAMES, PERIODS, fake_period, fake_start, fake_wait, fake_stop};
}

static size_t half_pull(void *self, float *out, size_t frames) {
    (void)self;
    for (size_t i = 0; i < frames; i++) {
        out[2 * i] = out[2 * i + 1] = 0.5f;
    }
    return frames / 2; /* a stream that ran short */
}

static struct engine e;

/* The ring is filled before the start, each period played is refilled, and
 * the run ends at the count asked for. */
static void test_the_ring_is_kept_ahead(void) {
    static const int64_t counts[] = {1, 2, 3, 4, 5, 6};
    struct fake f = {.counts = counts};
    struct soundd_device d = device_of(&f);
    struct chain c = {0};
    struct tone t;
    struct soundd_source s;
    source_tone_init(&t, &s, 1000.0, 48000, 0.25f);
    CHECK(engine_init(&e, &d, &c) == 0 && engine_add_source(&e, &s) == 0);
    CHECK(engine_run(&e, 6) == 0);
    CHECK(f.started == 1 && f.stopped == 1 && e.stats.played == 6 && e.stats.periods == 6 + PERIODS);
    CHECK(e.stats.underruns == 0 && e.stats.peak > 0.2f && e.stats.peak <= 0.25f);
}

/* Periods the device played that were never written are counted, and the
 * engine catches up past them rather than writing behind the device. */
static void test_an_underrun_is_counted_and_passed(void) {
    static const int64_t counts[] = {1, 9, 10};
    struct fake f = {.counts = counts};
    struct soundd_device d = device_of(&f);
    struct chain c = {0};
    CHECK(engine_init(&e, &d, &c) == 0);
    CHECK(engine_run(&e, 10) == 0);
    CHECK(e.stats.underruns == 9 - (1 + PERIODS) && e.stats.periods == 10 + PERIODS);
}

static void test_a_failed_device_stops_the_run(void) {
    static const int64_t counts[] = {1, -1};
    struct fake f = {.counts = counts};
    struct soundd_device d = device_of(&f);
    struct chain c = {0};
    CHECK(engine_init(&e, &d, &c) == 0 && engine_run(&e, 0) == -1 && f.stopped == 1);
}

/* A short source is silence for the rest of its period; the chain runs on the
 * mix; sources past the limit are refused. */
static void test_the_mix_goes_through_the_chain(void) {
    static const int64_t counts[] = {0};
    struct fake f = {.counts = counts};
    struct soundd_device d = device_of(&f);
    struct chain c = {0};
    struct soundd_stage g;
    struct soundd_source half = {.pull = half_pull, .gain = 1.0f};
    CHECK(stage_gain_create(&g) == 0 && chain_add(&c, &g) == 0 && chain_set(&c, "gain", "gain", "-6.0206") == 0);
    CHECK(engine_init(&e, &d, &c) == 0 && engine_add_source(&e, &half) == 0);
    engine_fill_period(&e);
    CHECK(f.ring[0][0] == 8192 && f.ring[0][FRAMES - 1] == 8192 && f.ring[0][FRAMES] == 0);
    CHECK(e.stats.short_sources == 1);
    for (unsigned i = 1; i < ENGINE_SOURCES_MAX; i++) {
        CHECK(engine_add_source(&e, &half) == 0);
    }
    CHECK(engine_add_source(&e, &half) == -1);
    chain_destroy(&c);
}

/* With nothing playing the chain rests after ENGINE_QUIET_BEFORE_REST silent periods, the device gets
 * zeroes, and the first sound wakes the chain again. The stage counts its calls. */
static unsigned stage_calls;
static bool is_playing;

static void counting_process(void *self, float *samples, uint32_t frames) {
    (void)self, (void)samples, (void)frames;
    stage_calls++;
}

static int counting_configure(void *self, uint32_t rate, uint32_t channels) {
    (void)self, (void)rate, (void)channels;
    return 0;
}

static size_t sometimes_pull(void *self, float *out, size_t frames) {
    (void)self;
    for (size_t i = 0; i < 2u * frames; i++) {
        out[i] = is_playing ? 0.25f : 0.0f;
    }
    return frames;
}

static void test_the_chain_rests_in_silence(void) {
    static const int64_t counts[] = {0};
    struct fake f = {.counts = counts};
    struct soundd_device d = device_of(&f);
    struct chain c = {0};
    struct soundd_stage counting = {.name = "counting", .process = counting_process, .configure = counting_configure};
    struct soundd_source s = {.pull = sometimes_pull, .gain = 1.0f};
    stage_calls = 0, is_playing = false;
    CHECK(chain_add(&c, &counting) == 0 && engine_init(&e, &d, &c) == 0 && engine_add_source(&e, &s) == 0);
    for (unsigned i = 0; i < ENGINE_QUIET_BEFORE_REST + 50u; i++) {
        engine_fill_period(&e);
    }
    CHECK(stage_calls == ENGINE_QUIET_BEFORE_REST && e.stats.silent_periods == 50);
    is_playing = true;
    f.ring[e.stats.periods % PERIODS][0] = 77; /* must be written over */
    engine_fill_period(&e);
    CHECK(stage_calls == ENGINE_QUIET_BEFORE_REST + 1u && e.stats.silent_periods == 50);
    is_playing = false;
    engine_fill_period(&e); /* one silent period is not a rest yet */
    CHECK(stage_calls == ENGINE_QUIET_BEFORE_REST + 2u);
}

static void test_devices_it_cannot_drive_are_refused(void) {
    struct fake f = {0};
    struct soundd_device d = device_of(&f);
    struct chain c = {0};
    d.period_frames = ENGINE_PERIOD_MAX + 1u;
    CHECK(engine_init(&e, &d, &c) == -1);
    d.period_frames = FRAMES, d.periods = 1;
    CHECK(engine_init(&e, &d, &c) == -1);
}

int main(void) {
    RUN(test_the_ring_is_kept_ahead);
    RUN(test_an_underrun_is_counted_and_passed);
    RUN(test_a_failed_device_stops_the_run);
    RUN(test_the_mix_goes_through_the_chain);
    RUN(test_the_chain_rests_in_silence);
    RUN(test_devices_it_cannot_drive_are_refused);
    return check_failures != 0;
}
