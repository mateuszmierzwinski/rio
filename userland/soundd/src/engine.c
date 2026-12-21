#include "engine.h"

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

void engine_fill_period(struct engine *e) {
    const size_t frames = e->device->period_frames;
    float peak;
    mix_clear(e->mix, 2u * frames);
    for (uint32_t i = 0; i < e->sources; i++) {
        mix_source(e, e->source[i], frames);
    }
    chain_process(e->chain, e->mix, (uint32_t)frames);
    peak = mix_peak(e->mix, 2u * frames);
    e->stats.peak = peak > e->stats.peak ? peak : e->stats.peak;
    frames_to_s16(e->mix, e->device->period(e->device->self, e->stats.periods), 2u * frames);
    e->stats.periods++;
}

/* Keeps the ring full ahead of what was played; a period played before it was
 * written was an underrun, and the count catches up past it. */
static void keep_ahead(struct engine *e, uint64_t played) {
    e->stats.played = played;
    if (played > e->stats.periods) {
        e->stats.underruns += played - e->stats.periods;
        e->stats.periods = played;
    }
    while (e->stats.periods < played + e->device->periods) {
        engine_fill_period(e);
    }
}

int engine_run(struct engine *e, uint64_t periods) {
    keep_ahead(e, 0);
    if (e->device->start(e->device->self) != 0) {
        return -1;
    }
    while (periods == 0 || e->stats.played < periods) {
        int64_t played = e->device->wait(e->device->self);
        if (played < 0) {
            e->device->stop(e->device->self);
            return -1;
        }
        keep_ahead(e, (uint64_t)played);
    }
    e->device->stop(e->device->self);
    return 0;
}
