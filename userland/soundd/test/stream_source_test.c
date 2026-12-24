#include "stream_source.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

static struct streams_area *area;
static struct stream_source src;
static float out[2 * 1024];
static int woken;

static void count_wake(_Atomic uint32_t *word) {
    (void)word;
    woken++;
}

static bool dead(uint32_t pid) {
    (void)pid;
    return false;
}

static bool living(uint32_t pid) {
    (void)pid;
    return true;
}

/* Slot 0 playing `frames` frames of `value`, mono, at `rate`. */
static struct stream_slot *playing(uint32_t rate, uint32_t channels, uint32_t frames, int16_t value) {
    struct stream_slot *s = &area->slot[0];
    memset(area, 0, sizeof *area);
    stream_source_free(&src);
    stream_source_init(&src, area, 0, 48000, count_wake);
    s->rate = rate, s->channels = channels, s->gain = 1.0f, s->pid = 1;
    for (uint32_t i = 0; i < frames; i++) {
        s->ring[2 * i] = value, s->ring[2 * i + 1] = value;
    }
    atomic_store(&s->written, frames);
    atomic_store(&s->state, STREAM_PLAYING);
    return s;
}

static void test_a_stream_at_the_device_rate(void) {
    struct stream_slot *s = playing(48000, 1, 1000, 16384);
    woken = 0;
    CHECK(src.source.pull(src.source.self, out, 480) == 480);
    CHECK(fabsf(out[0] - 0.5f) < 1e-4f && fabsf(out[959] - 0.5f) < 1e-4f);
    CHECK(atomic_load(&s->read) >= 480u && atomic_load(&s->read) <= 480u + STREAM_CHUNK); /* read in chunks */
    CHECK(woken == 1 && src.source.gain == 1.0f && src.carried == atomic_load(&s->read) - 480u);
}

/* 44.1 kHz: about 441 frames make 480; the DC level comes through. */
static void test_a_stream_resampled(void) {
    struct stream_slot *s = playing(44100, 2, 4000, 8192);
    size_t got = src.source.pull(src.source.self, out, 480);
    CHECK(got == 480);
    CHECK(atomic_load(&s->read) >= 441u && atomic_load(&s->read) <= 441u + STREAM_CHUNK);
    CHECK(fabsf(out[2 * 400] - 0.25f) < 1e-3f);
}

/* A slot's lies play silence: a rate of 0, seven channels, counters further
 * apart than the ring, a gain that is not one. */
static void test_a_lying_slot_plays_silence(void) {
    struct stream_slot *s = playing(0, 1, 100, 16384);
    CHECK(src.source.pull(src.source.self, out, 64) == 64 && out[0] == 0.0f && src.refused == 1);
    s = playing(48000, 7, 100, 16384);
    CHECK(src.source.pull(src.source.self, out, 64) == 64 && out[0] == 0.0f);
    s = playing(48000, 1, 100, 16384);
    atomic_store(&s->written, 100u + STREAMS_RING_FRAMES + 1u);
    CHECK(src.source.pull(src.source.self, out, 64) == 0 && atomic_load(&s->read) == 0u);
    s = playing(48000, 1, 100, 16384);
    s->gain = NAN;
    (void)src.source.pull(src.source.self, out, 64);
    CHECK(src.source.gain == 0.0f);
    s->gain = 7.0f;
    (void)src.source.pull(src.source.self, out, 64);
    CHECK(src.source.gain == 0.0f);
}

static void test_a_free_slot_is_silent_and_untouched(void) {
    struct stream_slot *s = playing(48000, 1, 100, 16384);
    atomic_store(&s->state, STREAM_FREE);
    CHECK(src.source.pull(src.source.self, out, 64) == 64 && out[0] == 0.0f && atomic_load(&s->read) == 0u);
}

/* A dead program's slot is closed; a closed one is freed once played out. */
static void test_slots_are_tended(void) {
    struct stream_slot *s = playing(48000, 1, 64, 100);
    stream_source_tend(&src, living);
    CHECK(atomic_load(&s->state) == STREAM_PLAYING);
    stream_source_tend(&src, dead);
    CHECK(atomic_load(&s->state) == STREAM_CLOSED);
    stream_source_tend(&src, dead);
    CHECK(atomic_load(&s->state) == STREAM_CLOSED); /* frames still to play */
    CHECK(src.source.pull(src.source.self, out, 64) == 64);
    stream_source_tend(&src, dead);
    CHECK(atomic_load(&s->state) == STREAM_FREE);
}

/* Paused: silence, nothing taken; resumed: it plays from where it was. */
static void test_a_paused_stream_keeps_its_frames(void) {
    struct stream_slot *s = playing(48000, 1, 1000, 16384);
    atomic_store(&s->paused, 1u);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && out[0] == 0.0f && atomic_load(&s->read) == 0u);
    atomic_store(&s->paused, 0u);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && fabsf(out[0] - 0.5f) < 1e-4f);
}

/* A flush drops what is queued and what was carried; frames written after it play. */
static void test_a_flush_drops_what_is_queued(void) {
    struct stream_slot *s = playing(48000, 1, 1000, 16384);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && src.carried > 0u);
    atomic_fetch_add(&s->flushes, 1u);
    CHECK(src.source.pull(src.source.self, out, 480) == 0); /* nothing left to play */
    CHECK(atomic_load(&s->read) == 1000u && src.carried == 0u);
    for (uint32_t i = 1000; i < 1600; i++) {
        s->ring[2 * i] = s->ring[2 * i + 1] = 8192;
    }
    atomic_store(&s->written, 1600u);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && fabsf(out[0] - 0.25f) < 1e-4f);
}

/* A flush left unhonoured by a closed stream does not eat the next program's frames. */
static void test_a_freed_slot_forgets_old_flushes(void) {
    struct stream_slot *s = playing(48000, 1, 0, 0);
    atomic_fetch_add(&s->flushes, 3u);
    atomic_store(&s->state, STREAM_CLOSED);
    stream_source_tend(&src, living);
    CHECK(atomic_load(&s->state) == STREAM_FREE && src.flushes_seen == 3u);
    for (uint32_t i = 0; i < 600; i++) {
        s->ring[2 * i] = s->ring[2 * i + 1] = 16384;
    }
    atomic_store(&s->written, 600u), atomic_store(&s->read, 0u), atomic_store(&s->state, STREAM_PLAYING);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && fabsf(out[0] - 0.5f) < 1e-4f);
}

/* A mixer's volumes scale the stream: the program's own and the master,
 * each a percent squared; a word nobody could have set counts as full. */
static void test_a_mixer_turns_a_stream_down(void) {
    struct stream_slot *s = playing(48000, 1, 4000, 16384);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && src.source.gain == 1.0f);
    atomic_store(&s->volume, streams_level_word(50));
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && fabsf(src.source.gain - 0.25f) < 1e-6f);
    atomic_store(&area->master, streams_level_word(50));
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && fabsf(src.source.gain - 0.0625f) < 1e-6f);
    atomic_store(&s->volume, streams_level_word(0));
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && src.source.gain == 0.0f);
    atomic_store(&s->volume, 0xffffffffu), atomic_store(&area->master, 102u);
    CHECK(src.source.pull(src.source.self, out, 480) == 480 && src.source.gain == 1.0f);
}

static void test_level_and_effect_words(void) {
    CHECK(streams_level_word(0) == 1u && streams_level_word(100) == 101u && streams_level_word(4000) == 101u);
    CHECK(streams_level_percent(0) == 100u && streams_level_percent(1) == 0u && streams_level_percent(101) == 100u);
    CHECK(streams_level_percent(102) == 100u && streams_level(1) == 0.0f && streams_level(101) == 1.0f);
    CHECK(streams_effect(0) == NULL && streams_effect(STREAMS_EFFECTS + 1u) == NULL && streams_effect(0xffffffffu) == NULL);
    CHECK(strcmp(streams_effect(1), "none") == 0 && strcmp(streams_effect(STREAMS_EFFECTS), "spectralx") == 0);
    CHECK(sizeof(struct stream_slot) == 16u * 4u + sizeof(int16_t) * STREAMS_RING_FRAMES * 2u); /* the area's layout is as it was */
}

int main(void) {
    area = calloc(1, sizeof *area);
    stream_source_init(&src, area, 0, 48000, count_wake);
    RUN(test_a_stream_at_the_device_rate);
    RUN(test_a_stream_resampled);
    RUN(test_a_lying_slot_plays_silence);
    RUN(test_a_free_slot_is_silent_and_untouched);
    RUN(test_slots_are_tended);
    RUN(test_a_paused_stream_keeps_its_frames);
    RUN(test_a_flush_drops_what_is_queued);
    RUN(test_a_freed_slot_forgets_old_flushes);
    RUN(test_a_mixer_turns_a_stream_down);
    RUN(test_level_and_effect_words);
    stream_source_free(&src);
    free(area);
    return check_failures != 0;
}
