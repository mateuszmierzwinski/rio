#include "engine.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "frames.h"
#include "mix.h"

int engine_init(struct engine *e, struct soundd_device *device, struct chain *chain) {
    *e = (struct engine){.device = device, .chain = chain};
    if (device->period_frames == 0 || device->period_frames > ENGINE_PERIOD_MAX || device->periods < 2) {
        return -1;
    }
    return chain_configure(chain, device->rate, 2);
}

int engine_add_source(struct engine *e, struct soundd_source *s) {
    if (e->sources >= ENGINE_SOURCES_MAX) {
        return -1;
    }
    e->source[e->sources++] = s;
    return 0;
}

/* One source into the mix; what it did not have is silence. */
static void mix_source(struct engine *e, struct soundd_source *s, size_t frames) {
    size_t got = s->pull(s->self, e->scratch, frames);
    if (got < frames) {
        e->stats.short_sources++;
        mix_clear(e->scratch + 2u * got, 2u * (frames - got));
    }
    mix_add(e->mix, e->scratch, 2u * frames, s->gain);
}

/* Whether this period's mix is silence after enough of it for the chain to rest (engine.h). */
static bool chain_may_rest(struct engine *e, size_t frames) {
    e->quiet_for = mix_peak(e->mix, 2u * frames) == 0.0f ? e->quiet_for + 1u : 0u;
    return e->quiet_for > ENGINE_QUIET_BEFORE_REST;
}

void engine_fill_period(struct engine *e) {
    const size_t frames = e->device->period_frames;
    float peak;
    mix_clear(e->mix, 2u * frames);
    for (uint32_t i = 0; i < e->sources; i++) {
        mix_source(e, e->source[i], frames);
    }
    if (chain_may_rest(e, frames)) {
        memset(e->device->period(e->device->self, e->stats.periods), 0, 2u * frames * sizeof(int16_t));
        e->quiet_for = ENGINE_QUIET_BEFORE_REST + 1u; /* held there: it must not wrap in a long silence */
        e->stats.silent_periods++;
        e->stats.periods++;
        return;
    }
    chain_process(e->chain, e->mix, (uint32_t)frames);
    peak = mix_peak(e->mix, 2u * frames);
    e->stats.peak = peak > e->stats.peak ? peak : e->stats.peak;
    frames_to_s16(e->mix, e->device->period(e->device->self, e->stats.periods), 2u * frames);
    e->stats.periods++;
}

static double clock_of(const struct engine *e) {
    return e->clock != NULL ? e->clock() : 0.0;
}

static void note_underruns(struct engine *e, uint64_t n) {
    for (uint64_t i = 0; i < n && e->stats.underruns + i < ENGINE_UNDERRUNS_KEPT; i++) {
        e->stats.underrun_at[e->stats.underruns + i] = clock_of(e) - e->started;
    }
    e->stats.underruns += n;
}

/* Keeps the ring full ahead of what was played; a period played before it was
 * written was an underrun, and the count catches up past it. */
static void keep_ahead(struct engine *e, uint64_t played) {
    e->stats.played = played;
    if (played > e->stats.periods) {
        note_underruns(e, played - e->stats.periods);
        e->stats.periods = played;
    }
    while (e->stats.periods < played + e->device->periods) {
        double from = clock_of(e), took;
        engine_fill_period(e);
        took = clock_of(e) - from;
        e->stats.worst_fill = took > e->stats.worst_fill ? took : e->stats.worst_fill;
    }
}

/* The device's wait, timed: anything much past a period is the engine woken late. */
static int64_t timed_wait(struct engine *e) {
    double from = clock_of(e), took;
    int64_t played = e->device->wait(e->device->self);
    took = clock_of(e) - from;
    e->stats.worst_wait = took > e->stats.worst_wait ? took : e->stats.worst_wait;
    return played;
}

int engine_run(struct engine *e, uint64_t periods) {
    e->started = clock_of(e);
    keep_ahead(e, 0);
    if (e->device->start(e->device->self) != 0) {
        return -1;
    }
    while (periods == 0 || e->stats.played < periods) {
        int64_t played = timed_wait(e);
        if (played < 0) {
            e->device->stop(e->device->self);
            return -1;
        }
        keep_ahead(e, (uint64_t)played);
        if (e->between != NULL) {
            e->between(e->between_ctx);
        }
    }
    e->device->stop(e->device->self);
    return 0;
}
