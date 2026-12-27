/* The asynchronous API against a fake soundd (plan E3.4): driven the way
 * mpv's and Firefox's (cubeb's) PulseAudio code drives it, through the
 * threaded mainloop's lock, wait and signal. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <pulse/pulseaudio.h>

#include "check.h"
#include "fake_soundd.h"
#include "internal.h"

static pa_threaded_mainloop *ml;
static pa_context *ctx;
static struct streams_area *area;
static int writes, underflows, latency_updates, successes, sinks, sink_eols, sources, inputs, timer_fired;
static uint32_t input_index;
static char default_sink[64];

static void sleep_ms(long ms) {
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

static void signal_loop(void) { pa_threaded_mainloop_signal(ml, 0); }

static void context_state(pa_context *c, void *u) {
    (void)c, (void)u;
    signal_loop();
}

static void stream_state(pa_stream *s, void *u) {
    (void)s, (void)u;
    signal_loop();
}

/* Waits (the lock held) until the context is ready or will never be. */
static pa_context_state_t connect_context(void) {
    pa_context_state_t st;
    ctx = pa_context_new(pa_threaded_mainloop_get_api(ml), "async_test");
    pa_context_set_state_callback(ctx, context_state, NULL);
    pa_context_connect(ctx, NULL, PA_CONTEXT_NOFLAGS, NULL);
    while ((st = pa_context_get_state(ctx)) != PA_CONTEXT_READY && PA_CONTEXT_IS_GOOD(st)) {
        pa_threaded_mainloop_wait(ml);
    }
    return st;
}

/* A tone, written whenever asked, as cubeb's write callback does (begin_write). */
static void write_cb(pa_stream *s, size_t nbytes, void *u) {
    void *buf;
    size_t n = nbytes;
    (void)u;
    if (pa_stream_begin_write(s, &buf, &n) == 0) {
        memset(buf, 0, n);
        pa_stream_write(s, buf, n, NULL, 0, PA_SEEK_RELATIVE);
        writes++;
    }
}

static void underflow_cb(pa_stream *s, void *u) {
    (void)s, (void)u;
    underflows++;
}

static void latency_cb(pa_stream *s, void *u) {
    (void)s, (void)u;
    latency_updates++;
    signal_loop();
}

static void success_cb(pa_stream *s, int success, void *u) {
    (void)s, (void)u;
    successes += success;
    signal_loop();
}

static void wait_op(pa_operation *o) {
    while (o != NULL && pa_operation_get_state(o) == PA_OPERATION_RUNNING) {
        pa_threaded_mainloop_wait(ml);
    }
    pa_operation_unref(o);
}

static pa_stream *ready_stream(const pa_sample_spec *ss, pa_stream_flags_t flags) {
    pa_stream *s = pa_stream_new(ctx, "tone", ss, NULL);
    pa_buffer_attr attr = {(uint32_t)-1, (uint32_t)pa_usec_to_bytes(100000, ss), (uint32_t)-1, (uint32_t)-1,
                           (uint32_t)-1};
    pa_stream_set_state_callback(s, stream_state, NULL);
    pa_stream_set_write_callback(s, write_cb, NULL);
    pa_stream_set_underflow_callback(s, underflow_cb, NULL);
    pa_stream_set_latency_update_callback(s, latency_cb, NULL);
    CHECK(pa_stream_connect_playback(s, NULL, &attr, flags, NULL, NULL) == 0);
    while (PA_STREAM_IS_GOOD(pa_stream_get_state(s)) && pa_stream_get_state(s) != PA_STREAM_READY) {
        pa_threaded_mainloop_wait(ml);
    }
    return s;
}

static void unlocked_sleep(long ms) {
    pa_threaded_mainloop_unlock(ml);
    sleep_ms(ms);
    pa_threaded_mainloop_lock(ml);
}

/* Played: written when asked, taken by the server, timed. */
static void test_a_stream_plays(void) {
    const pa_sample_spec ss = {PA_SAMPLE_FLOAT32LE, 44100, 2};
    pa_usec_t t1 = 0, t2 = 0, latency = 0;
    pa_stream *s;
    pa_threaded_mainloop_lock(ml);
    s = ready_stream(&ss, PA_STREAM_INTERPOLATE_TIMING | PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_ADJUST_LATENCY);
    CHECK(pa_stream_get_state(s) == PA_STREAM_READY && strcmp(pa_stream_get_device_name(s), "rio.jack") == 0);
    CHECK(pa_stream_get_buffer_attr(s)->tlength == 4410u * 8u && pa_stream_get_buffer_attr(s)->minreq > 0);
    unlocked_sleep(300);
    CHECK(writes > 0 && pa_stream_get_time(s, &t1) == 0 && t1 > 0);
    CHECK(pa_stream_get_latency(s, &latency, NULL) == 0 && latency > 0 && latency <= 200000u);
    unlocked_sleep(100);
    CHECK(pa_stream_get_time(s, &t2) == 0 && t2 > t1 && latency_updates > 0);
    CHECK(pa_stream_get_timing_info(s) != NULL && pa_stream_get_timing_info(s)->write_index > 0);
    wait_op(pa_stream_update_timing_info(s, NULL, NULL));
    pa_stream_disconnect(s);
    CHECK(pa_stream_get_state(s) == PA_STREAM_TERMINATED);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(ml);
}

static uint32_t slot_read(void) {
    for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
        if (atomic_load(&area->slot[i].state) == STREAM_PLAYING) {
            return atomic_load(&area->slot[i].read);
        }
    }
    return 0;
}

/* Corked: nothing taken, nothing asked; flushed: nothing left; uncorked: on again. */
static void test_cork_flush_and_drain(void) {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, 48000, 2};
    pa_stream *s;
    uint32_t before;
    pa_threaded_mainloop_lock(ml);
    s = ready_stream(&ss, PA_STREAM_NOFLAGS);
    unlocked_sleep(100);
    successes = 0;
    wait_op(pa_stream_cork(s, 1, success_cb, NULL));
    CHECK(successes == 1 && pa_stream_is_corked(s) == 1);
    before = slot_read(), writes = 0;
    unlocked_sleep(100);
    CHECK(slot_read() == before && writes == 0);
    wait_op(pa_stream_flush(s, success_cb, NULL));
    unlocked_sleep(30);
    CHECK(successes == 2 && stream_unplayed_frames(s) == 0);
    wait_op(pa_stream_cork(s, 0, success_cb, NULL));
    unlocked_sleep(100);
    CHECK(writes > 0 && slot_read() > before);
    pa_stream_set_write_callback(s, NULL, NULL);
    wait_op(pa_stream_drain(s, success_cb, NULL));
    CHECK(successes == 4 && stream_unplayed_frames(s) == 0);
    unlocked_sleep(30);
    CHECK(underflows > 0);
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(ml);
}

static void sink_cb(pa_context *c, const pa_sink_info *i, int eol, void *u) {
    (void)c, (void)u;
    if (eol != 0) {
        sink_eols += eol;
        signal_loop();
        return;
    }
    sinks += i->sample_spec.rate == 48000 && i->n_ports == 1 && i->active_port == i->ports[0] &&
             strcmp(pa_proplist_gets(i->proplist, PA_PROP_DEVICE_VENDOR_NAME), "StarFive") == 0;
}

static void source_cb(pa_context *c, const pa_source_info *i, int eol, void *u) {
    (void)c, (void)u;
    sources += i != NULL ? 100 : eol;
    signal_loop();
}

static void server_cb(pa_context *c, const pa_server_info *i, void *u) {
    (void)c, (void)u;
    snprintf(default_sink, sizeof default_sink, "%s", i->default_sink_name);
    signal_loop();
}

static void input_cb(pa_context *c, const pa_sink_input_info *i, int eol, void *u) {
    (void)c, (void)u;
    if (eol == 0) {
        inputs++, input_index = i->index;
    } else {
        sink_eols += eol;
    }
    signal_loop();
}

static void context_success(pa_context *c, int success, void *u) {
    (void)c, (void)u;
    successes += success;
    signal_loop();
}

static float slot_gain(void) {
    for (uint32_t i = 0; i < STREAMS_SLOTS; i++) {
        if (atomic_load(&area->slot[i].state) == STREAM_PLAYING) {
            return area->slot[i].gain;
        }
    }
    return -1.0f;
}

/* The one sink, no source, the stream as a sink input whose volume is soundd's gain. */
static void test_introspection_and_volume(void) {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, 48000, 2};
    pa_cvolume half;
    pa_stream *s;
    pa_threaded_mainloop_lock(ml);
    s = ready_stream(&ss, PA_STREAM_NOFLAGS);
    sinks = sink_eols = sources = 0;
    wait_op(pa_context_get_server_info(ctx, server_cb, NULL));
    wait_op(pa_context_get_sink_info_by_name(ctx, default_sink, sink_cb, NULL));
    wait_op(pa_context_get_sink_info_list(ctx, sink_cb, NULL));
    wait_op(pa_context_get_source_info_list(ctx, source_cb, NULL));
    CHECK(strcmp(default_sink, "rio.jack") == 0 && sinks == 2 && sink_eols == 2 && sources == 1);
    wait_op(pa_context_get_sink_info_by_name(ctx, "hdmi", sink_cb, NULL));
    CHECK(sink_eols == 1 && pa_context_errno(ctx) == PA_ERR_NOENTITY);
    wait_op(pa_context_get_sink_input_info(ctx, pa_stream_get_index(s), input_cb, NULL));
    CHECK(inputs == 1 && input_index == pa_stream_get_index(s));
    successes = 0;
    pa_cvolume_set(&half, 2, pa_sw_volume_from_linear(0.125));
    wait_op(pa_context_set_sink_input_volume(ctx, pa_stream_get_index(s), &half, context_success, NULL));
    CHECK(successes == 1 && fabsf(slot_gain() - 0.125f) < 1e-3f);
    wait_op(pa_context_set_sink_input_mute(ctx, pa_stream_get_index(s), 1, context_success, NULL));
    CHECK(successes == 2 && slot_gain() == 0.0f);
    wait_op(pa_context_set_sink_input_volume(ctx, 999, &half, context_success, NULL));
    CHECK(successes == 2 && pa_context_errno(ctx) == PA_ERR_NOENTITY);
    wait_op(pa_context_move_sink_input_by_name(ctx, pa_stream_get_index(s), "rio.jack", context_success, NULL));
    wait_op(pa_context_move_sink_input_by_index(ctx, pa_stream_get_index(s), 0, context_success, NULL));
    CHECK(successes == 4); /* the one sink there is: a move to it succeeds and moves nothing */
    wait_op(pa_context_move_sink_input_by_name(ctx, pa_stream_get_index(s), "elsewhere", context_success, NULL));
    wait_op(pa_context_move_sink_input_by_index(ctx, 999, 0, context_success, NULL));
    CHECK(successes == 4 && pa_context_errno(ctx) == PA_ERR_NOENTITY);
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(ml);
}

/* What is refused, and why. */
static void test_refusals(void) {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, 48000, 2}, bad = {PA_SAMPLE_S16LE, 0, 2};
    pa_stream *s, *rec;
    pa_threaded_mainloop_lock(ml);
    CHECK(pa_stream_new(ctx, "bad", &bad, NULL) == NULL && pa_context_errno(ctx) == PA_ERR_INVALID);
    rec = pa_stream_new(ctx, "rec", &ss, NULL);
    CHECK(pa_stream_connect_record(rec, NULL, NULL, PA_STREAM_NOFLAGS) < 0 &&
          pa_context_errno(ctx) == PA_ERR_NOTSUPPORTED);
    CHECK(pa_stream_write(rec, "abcd", 4, NULL, 0, PA_SEEK_RELATIVE) < 0 && pa_context_errno(ctx) == PA_ERR_BADSTATE);
    CHECK(pa_stream_connect_playback(rec, "hdmi", NULL, PA_STREAM_NOFLAGS, NULL, NULL) < 0 &&
          pa_context_errno(ctx) == PA_ERR_NOENTITY);
    pa_stream_unref(rec);
    s = ready_stream(&ss, PA_STREAM_NOFLAGS);
    CHECK(pa_stream_write(s, "abc", 3, NULL, 0, PA_SEEK_RELATIVE) < 0 && pa_context_errno(ctx) == PA_ERR_INVALID);
    CHECK(pa_stream_write(s, "abcd", 4, NULL, 0, PA_SEEK_ABSOLUTE) < 0 &&
          pa_context_errno(ctx) == PA_ERR_NOTSUPPORTED);
    CHECK(pa_stream_write(s, NULL, 4, NULL, 0, PA_SEEK_RELATIVE) < 0 && pa_context_errno(ctx) == PA_ERR_INVALID);
    CHECK(pa_stream_update_sample_rate(s, 44100, NULL, NULL) == NULL && pa_context_errno(ctx) == PA_ERR_BADSTATE);
    CHECK(pa_stream_readable_size(s) == (size_t)-1 && pa_stream_peek(s, NULL, NULL) < 0);
    CHECK(pa_context_drain(ctx, NULL, NULL) == NULL);
    pa_stream_disconnect(s);
    CHECK(pa_stream_disconnect(s) < 0 && pa_context_errno(ctx) == PA_ERR_BADSTATE);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(ml);
}

/* More than maxlength at once is refused; the stream's held frames stay bounded. */
static void test_a_write_past_maxlength_is_refused(void) {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, 48000, 2};
    pa_buffer_attr small = {48000u, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1};
    static char big[200000];
    pa_stream *s;
    pa_threaded_mainloop_lock(ml);
    s = pa_stream_new(ctx, "big", &ss, NULL);
    pa_stream_set_state_callback(s, stream_state, NULL);
    pa_stream_connect_playback(s, NULL, &small, PA_STREAM_START_CORKED, NULL, NULL);
    while (pa_stream_get_state(s) == PA_STREAM_CREATING) {
        pa_threaded_mainloop_wait(ml);
    }
    CHECK(pa_stream_get_buffer_attr(s)->maxlength == 48000u);
    CHECK(pa_stream_write(s, big, sizeof big, NULL, 0, PA_SEEK_RELATIVE) < 0 &&
          pa_context_errno(ctx) == PA_ERR_TOOLARGE);
    CHECK(pa_stream_write(s, big, 40000, NULL, 0, PA_SEEK_RELATIVE) == 0);
    CHECK(pa_stream_get_timing_info(s)->write_index == 40000);
    CHECK(pa_stream_write(s, big, 4000, NULL, 0, PA_SEEK_RELATIVE) == 0);
    CHECK(pa_stream_get_timing_info(s)->write_index == 44000); /* current at every ask: the loop has not run in between */
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    pa_threaded_mainloop_unlock(ml);
}

static void timer_cb(pa_mainloop_api *a, pa_time_event *e, const struct timeval *tv, void *u) {
    (void)tv, (void)u;
    timer_fired++;
    a->time_free(e);
}

static void once_cb(pa_mainloop_api *a, void *u) {
    (void)a;
    *(int *)u += 1;
}

/* The plain mainloop: a monotonic timer (as cubeb's drain timer), api_once, quit. */
static void test_the_plain_mainloop(void) {
    pa_mainloop *m = pa_mainloop_new();
    pa_mainloop_api *api = pa_mainloop_get_api(m);
    pa_context *c = pa_context_new(api, "plain");
    int once = 0, retval = 0;
    pa_usec_t start = pa_rtclock_now();
    pa_context_rttime_new(c, pa_rtclock_now() + 20000u, timer_cb, NULL);
    pa_mainloop_api_once(api, once_cb, &once);
    while (timer_fired == 0) {
        pa_mainloop_iterate(m, 1, NULL);
    }
    CHECK(once == 1 && pa_rtclock_now() - start >= 20000u);
    pa_mainloop_quit(m, 7);
    CHECK(pa_mainloop_run(m, &retval) < 0 && retval == 7);
    pa_context_unref(c);
    pa_mainloop_free(m);
}

/* soundd gone: the stream fails; no soundd: the context fails to connect. */
static void test_without_a_server(void) {
    const pa_sample_spec ss = {PA_SAMPLE_S16LE, 48000, 2};
    pa_stream *s;
    pa_threaded_mainloop_lock(ml);
    s = ready_stream(&ss, PA_STREAM_NOFLAGS);
    fake_soundd_stop(true);
    while (pa_stream_get_state(s) == PA_STREAM_READY) {
        pa_threaded_mainloop_wait(ml);
    }
    CHECK(pa_stream_get_state(s) == PA_STREAM_FAILED && pa_context_errno(ctx) == PA_ERR_CONNECTIONTERMINATED);
    pa_stream_unref(s);
    pa_context_disconnect(ctx);
    pa_context_unref(ctx);
    CHECK(connect_context() == PA_CONTEXT_FAILED && pa_context_errno(ctx) == PA_ERR_CONNECTIONREFUSED);
    pa_context_unref(ctx);
    pa_threaded_mainloop_unlock(ml);
}

int main(void) {
    char path[512];
    const char *dir = getenv("TEST_TMPDIR");
    snprintf(path, sizeof path, "%s/streams-area", dir != NULL ? dir : "/tmp");
    area = fake_soundd_start(path);
    rio_pulse_use_device(path);
    ml = pa_threaded_mainloop_new();
    pa_threaded_mainloop_start(ml);
    pa_threaded_mainloop_lock(ml);
    CHECK(area != NULL && connect_context() == PA_CONTEXT_READY);
    pa_threaded_mainloop_unlock(ml);
    RUN(test_a_stream_plays);
    RUN(test_cork_flush_and_drain);
    RUN(test_introspection_and_volume);
    RUN(test_refusals);
    RUN(test_a_write_past_maxlength_is_refused);
    RUN(test_the_plain_mainloop);
    RUN(test_without_a_server);
    pa_threaded_mainloop_stop(ml);
    pa_threaded_mainloop_free(ml);
    return check_failures != 0;
}
