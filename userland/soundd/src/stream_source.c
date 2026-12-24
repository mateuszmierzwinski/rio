#include "stream_source.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define RATE_MIN 8000u
#define RATE_MAX 192000u

/* The slot's gain, as a number the mix can use: NaN, negative or past 1 is 0. */
static float sane_gain(float g) {
    return g >= 0.0f && g <= 1.0f ? g : 0.0f;
}

/* A resampler for the slot's rate and channels, kept while they last; false
 * for ones that make no sense. */
static bool ready_for(struct stream_source *s, uint32_t rate, uint32_t channels) {
    if (rate < RATE_MIN || rate > RATE_MAX || (channels != 1u && channels != 2u)) {
        return false;
    }
    if (rate == s->rate && channels == s->channels) {
        return true;
    }
    resampler_free(&s->rs);
    s->rate = s->channels = 0, s->carried = 0;
    if (resampler_init(&s->rs, rate, s->device_rate, 2) != 0) {
        return false;
    }
    s->rate = rate, s->channels = channels;
    return true;
}

/* n frames of the ring from frame `at`, as float stereo into s->in. */
static void take_frames(struct stream_source *s, const struct stream_slot *slot, uint32_t at, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        const int16_t *f = &slot->ring[(size_t)((at + i) % STREAMS_RING_FRAMES) * 2u];
        float l = (float)f[0] / 32768.0f;
        s->in[(size_t)i * 2u] = l;
        s->in[(size_t)i * 2u + 1u] = s->channels == 2u ? (float)f[1] / 32768.0f : l;
    }
}

/* Converts and resamples up to `room` output frames' worth from the ring into
 * the carry; returns the input frames used. */
static uint32_t refill(struct stream_source *s, struct stream_slot *slot, uint32_t read, uint32_t avail) {
    uint32_t room = STREAM_CARRY - s->carried;
    uint32_t n = avail < STREAM_CHUNK ? avail : STREAM_CHUNK;
    while (n > 0 && resampler_out_max(&s->rs, n) > room) {
        n /= 2u;
    }
    if (n == 0) {
        return 0;
    }
    take_frames(s, slot, read, n);
    s->carried += (uint32_t)resampler_run(&s->rs, s->in, n, s->carry + (size_t)s->carried * 2u, room);
    return n;
}

/* Hands out up to `frames` from the carry, keeping the rest. */
static size_t hand_out(struct stream_source *s, float *out, size_t frames) {
    size_t n = frames < s->carried ? frames : s->carried;
    memcpy(out, s->carry, n * 2u * sizeof *out);
    memmove(s->carry, s->carry + 2u * n, (s->carried - n) * 2u * sizeof *out);
    s->carried -= (uint32_t)n;
    return n;
}

/* What the slot has, once: its counters read a single time and their distance
 * bounded by the ring (anything else is a program lying, and plays nothing). */
static uint32_t available(const struct stream_slot *slot, uint32_t *read) {
    uint32_t written = atomic_load_explicit(&slot->written, memory_order_acquire);
    uint32_t avail;
    *read = atomic_load_explicit(&slot->read, memory_order_relaxed);
    avail = written - *read;
    return avail <= STREAMS_RING_FRAMES ? avail : 0u;
}

static size_t silence(float *out, size_t frames) {
    memset(out, 0, frames * 2u * sizeof *out);
    return frames;
}

/* A flush the program asked for since the last period: what is queued, and
 * what this side carries, dropped (soundd owns `read`, so only it moves it).
 * True while the program has the stream paused. */
static bool paused_or_flushed(struct stream_source *s, struct stream_slot *slot) {
    uint32_t flushes = atomic_load_explicit(&slot->flushes, memory_order_acquire), read = 0;
    if (flushes != s->flushes_seen) {
        uint32_t avail = available(slot, &read);
        s->flushes_seen = flushes, s->carried = 0;
        atomic_store_explicit(&slot->read, read + avail, memory_order_release);
    }
    return atomic_load_explicit(&slot->paused, memory_order_acquire) != 0;
}

/* Whether the slot's frames play this period: its numbers make sense (a
 * refusal counted when not), and the program has not paused it. */
static bool plays_now(struct stream_source *s, struct stream_slot *slot) {
    if (!ready_for(s, slot->rate, slot->channels)) {
        s->refused++;
        return false;
    }
    return !paused_or_flushed(s, slot);
}

static size_t stream_pull(void *self, float *out, size_t frames) {
    struct stream_source *s = self;
    struct stream_slot *slot = &s->area->slot[s->slot];
    uint32_t state = atomic_load_explicit(&slot->state, memory_order_acquire), read = 0, used = 0, avail;
    if (state != STREAM_PLAYING && state != STREAM_CLOSED) {
        return silence(out, frames);
    }
    if (!plays_now(s, slot)) {
        return silence(out, frames);
    }
    s->source.gain = sane_gain(slot->gain) * streams_level(atomic_load_explicit(&slot->volume, memory_order_relaxed)) *
                     streams_level(atomic_load_explicit(&s->area->master, memory_order_relaxed));
    avail = available(slot, &read);
    while (s->carried < frames && avail > used) {
        uint32_t n = refill(s, slot, read + used, avail - used);
        if (n == 0) {
            break;
        }
        used += n;
    }
    atomic_store_explicit(&slot->read, read + used, memory_order_release);
    if (used != 0 && s->wake != NULL) {
        atomic_fetch_add(&slot->space_wake, 1u); /* room now: a writer waiting for it goes on */
        s->wake(&slot->space_wake);
    }
    return hand_out(s, out, frames);
}

void stream_source_init(struct stream_source *s, struct streams_area *area, uint32_t slot, uint32_t device_rate,
                        void (*wake)(_Atomic uint32_t *word)) {
    memset(s, 0, sizeof *s);
    s->area = area, s->slot = slot, s->device_rate = device_rate, s->wake = wake;
    s->source = (struct soundd_source){.self = s, .pull = stream_pull, .gain = 0.0f};
}

void stream_source_free(struct stream_source *s) {
    resampler_free(&s->rs);
}

void stream_source_tend(struct stream_source *s, bool (*alive)(uint32_t pid)) {
    struct stream_slot *slot = &s->area->slot[s->slot];
    uint32_t state = atomic_load_explicit(&slot->state, memory_order_acquire), read = 0;
    bool drained = available(slot, &read) == 0 && s->carried == 0;
    if ((state == STREAM_PLAYING || state == STREAM_CLAIMED) && !alive(slot->pid)) {
        atomic_store_explicit(&slot->state, STREAM_CLOSED, memory_order_release);
    } else if (state == STREAM_CLOSED && drained) {
        s->flushes_seen = atomic_load_explicit(&slot->flushes, memory_order_acquire); /* the next program starts even */
        atomic_store_explicit(&slot->state, STREAM_FREE, memory_order_release);
    }
}
