/* stream_service — what the context's service does for each stream, every
 * 5 ms (plan E3.4): a connecting stream gets its slot; a ready one has its
 * held frames moved on, asks the program for more, and reports a start, an
 * underflow and (if asked) its timing. */
#include <errno.h>

#include "internal.h"

static void take_a_slot(pa_stream *s) {
    if (stream_open(&s->client, rio_pulse_device(), s->spec.rate, s->out_channels, 0.0f) != 0) {
        context_fail(s->context, pulse_error_of_errno(errno));
        stream_set_state(s, PA_STREAM_FAILED);
        return;
    }
    s->open = true;
    stream_apply_volume(s);
    stream_pause(&s->client, s->corked);
    stream_refresh_timing(s);
    stream_set_state(s, PA_STREAM_READY);
}

/* soundd gone (its pid cleared): the stream cannot go on. */
static bool server_gone(pa_stream *s) {
    if (atomic_load(&s->client.area->server) != 0) {
        return false;
    }
    stream_close_client(s);
    context_fail(s->context, PA_ERR_CONNECTIONTERMINATED);
    stream_set_state(s, PA_STREAM_FAILED);
    return true;
}

static void ask_for_data(pa_stream *s) {
    size_t n;
    if (s->corked || s->write_cb.fn.request == NULL) {
        return;
    }
    n = pa_stream_writable_size(s);
    if (n != (size_t)-1 && n >= s->attr.minreq) {
        pa_stream_ref(s);
        s->write_cb.fn.request(s, n, s->write_cb.userdata);
        pa_stream_unref(s);
    }
}

static void watch_start_and_underflow(pa_stream *s) {
    uint32_t unplayed = stream_unplayed_frames(s);
    if (!s->started && s->frames_written > unplayed) {
        s->started = true;
        notify(&s->started_cb, s);
    }
    if (!s->corked && s->had_data && !s->underflowed && unplayed == 0) {
        s->underflowed = true, s->since_underrun = 0;
        notify(&s->underflow_cb, s);
    }
}

static void update_timing_if_asked(pa_stream *s) {
    if ((s->flags & PA_STREAM_AUTO_TIMING_UPDATE) != 0 && pa_rtclock_now() - s->last_timing >= RIO_TIMING_USEC) {
        stream_refresh_timing(s);
        notify(&s->latency_cb, s);
    }
}

void stream_service(pa_stream *s) {
    if (s->state == PA_STREAM_CREATING) {
        take_a_slot(s);
    }
    if (s->state != PA_STREAM_READY || server_gone(s)) {
        return;
    }
    stream_push_pending(s);
    watch_start_and_underflow(s);
    if (s->state == PA_STREAM_READY) {
        ask_for_data(s);
    }
    if (s->state == PA_STREAM_READY) {
        update_timing_if_asked(s);
    }
}
