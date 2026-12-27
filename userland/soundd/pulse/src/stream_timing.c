/* stream_timing — where a stream is in time (plan E3.4). soundd's counters
 * are shared memory, so every answer is exact and current: no timing request
 * has to travel anywhere, and interpolation is just reading them again. */
#include <string.h>

#include "internal.h"

/* soundd's device latency: two periods (one being filled, one playing). */
static pa_usec_t sink_usec(const pa_stream *s) {
    const pa_context *c = s->context;
    return c->device_rate == 0 ? 0u : (pa_usec_t)c->period_frames * 2u * PA_USEC_PER_SEC / c->device_rate;
}

static pa_usec_t frames_usec(const pa_stream *s, uint64_t frames) {
    return frames * PA_USEC_PER_SEC / s->spec.rate;
}

/* The stream's counters as they are this moment, into its timing info. */
static void read_timing(pa_stream *s) {
    pa_timing_info *t = &s->timing;
    uint32_t unplayed = stream_unplayed_frames(s);
    memset(t, 0, sizeof *t);
    pa_gettimeofday(&t->timestamp);
    t->synchronized_clocks = 1, t->sink_usec = sink_usec(s);
    t->playing = s->state == PA_STREAM_READY && !s->corked && unplayed > 0;
    t->write_index = s->written_bytes;
    t->read_index = s->written_bytes - (int64_t)unplayed * (int64_t)s->frame;
    t->configured_sink_usec = pa_bytes_to_usec(s->attr.tlength, &s->spec);
    t->since_underrun = s->since_underrun;
}

void stream_refresh_timing(pa_stream *s) {
    read_timing(s);
    s->last_timing = pa_rtclock_now();
}

/* Current at every ask, as pa_stream_get_time is. A program that takes the
 * write index from here and the time from there (VLC: the latency is one
 * less the other) must be reading the same moment: answered from the last
 * periodic refresh, the write index stood still while the time ran on, the
 * latency fell without end, and VLC padded with silence and then flushed
 * (2026-12-27). The periodic refresh still says when the latency callback
 * is due; this leaves its clock alone. */
const pa_timing_info *pa_stream_get_timing_info(pa_stream *s) {
    if (s->state != PA_STREAM_READY) {
        context_fail(s->context, PA_ERR_NODATA);
        return NULL;
    }
    read_timing(s);
    return &s->timing;
}

int pa_stream_get_latency(pa_stream *s, pa_usec_t *r_usec, int *negative) {
    if (s->state != PA_STREAM_READY) {
        context_fail(s->context, PA_ERR_BADSTATE);
        return -PA_ERR_BADSTATE;
    }
    if (r_usec != NULL) {
        *r_usec = frames_usec(s, stream_unplayed_frames(s)) + sink_usec(s);
    }
    if (negative != NULL) {
        *negative = 0;
    }
    return 0;
}

/* Time played: what soundd has taken, less what it has yet to sound;
 * never going back unless the program said it may. */
int pa_stream_get_time(pa_stream *s, pa_usec_t *r_usec) {
    pa_usec_t taken, delay, now;
    if (s->state != PA_STREAM_READY) {
        context_fail(s->context, PA_ERR_BADSTATE);
        return -PA_ERR_BADSTATE;
    }
    taken = frames_usec(s, s->frames_written - stream_unplayed_frames(s)), delay = sink_usec(s);
    now = taken > delay ? taken - delay : 0u;
    if ((s->flags & PA_STREAM_NOT_MONOTONIC) == 0 && now < s->last_time) {
        now = s->last_time;
    }
    s->last_time = now;
    if (r_usec != NULL) {
        *r_usec = now;
    }
    return 0;
}

static bool timing_updated(pa_operation *o) {
    stream_refresh_timing(o->stream);
    notify(&o->stream->latency_cb, o->stream);
    if (o->cb.stream_success != NULL) {
        o->cb.stream_success(o->stream, 1, o->userdata);
    }
    return true;
}

static const struct operation_kind timing_kind = {.run = timing_updated};

pa_operation *pa_stream_update_timing_info(pa_stream *p, pa_stream_success_cb_t cb, void *userdata) {
    if (p->state != PA_STREAM_READY) {
        context_fail(p->context, PA_ERR_BADSTATE);
        return NULL;
    }
    return operation_new(p->context, p, &timing_kind, (union operation_cb){.stream_success = cb}, userdata);
}
