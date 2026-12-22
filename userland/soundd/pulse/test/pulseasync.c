/* pulseasync — a tone through libpulse's asynchronous API, written as mpv's
 * PulseAudio output is (plan E3.4): a threaded mainloop, a stream asked for
 * data by its write callback, timing updated automatically; corked for a
 * second midway, then drained.
 *
 *   pulseasync [seconds] */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <pulse/pulseaudio.h>

static pa_threaded_mainloop *ml;
static double phase;
static long requests, underflows;

static void wake(void) { pa_threaded_mainloop_signal(ml, 0); }

static void on_context(pa_context *c, void *u) { (void)c, (void)u, wake(); }

static void on_stream(pa_stream *s, void *u) { (void)s, (void)u, wake(); }

static void on_success(pa_stream *s, int ok, void *u) { (void)s, (void)ok, (void)u, wake(); }

static void on_underflow(pa_stream *s, void *u) { (void)s, (void)u, underflows++; }

/* A 330 Hz tone, float32 stereo, as much as asked for. */
static void on_write(pa_stream *s, size_t nbytes, void *u) {
    static float buf[2 * 8192];
    size_t frames = nbytes / 8u < 8192u ? nbytes / 8u : 8192u;
    (void)u;
    for (size_t i = 0; i < frames; i++, phase += 2.0 * M_PI * 330.0 / 44100.0) {
        buf[2 * i] = buf[2 * i + 1] = (float)(0.25 * sin(phase));
    }
    pa_stream_write(s, buf, frames * 8u, NULL, 0, PA_SEEK_RELATIVE);
    requests++;
}

static void wait_for(pa_operation *o) {
    while (o != NULL && pa_operation_get_state(o) == PA_OPERATION_RUNNING) {
        pa_threaded_mainloop_wait(ml);
    }
    if (o != NULL) {
        pa_operation_unref(o);
    }
}

static void report(pa_stream *s, const char *when) {
    pa_usec_t t = 0, l = 0;
    pa_stream_get_time(s, &t);
    pa_stream_get_latency(s, &l, NULL);
    printf("pulseasync: %-9s time %7.3f s, latency %5.1f ms, %ld requests\n", when, (double)t / 1e6, (double)l / 1e3,
           requests);
}

static void play_for(pa_stream *s, double seconds, const char *when) {
    struct timespec t = {(time_t)seconds, (long)((seconds - (double)(time_t)seconds) * 1e9)};
    pa_threaded_mainloop_unlock(ml);
    nanosleep(&t, NULL);
    pa_threaded_mainloop_lock(ml);
    report(s, when);
}

static pa_stream *connect_stream(pa_context *c) {
    const pa_sample_spec ss = {PA_SAMPLE_FLOAT32LE, 44100, 2};
    pa_stream *s = pa_stream_new(c, "pulseasync", &ss, NULL);
    pa_stream_set_state_callback(s, on_stream, NULL);
    pa_stream_set_write_callback(s, on_write, NULL);
    pa_stream_set_underflow_callback(s, on_underflow, NULL);
    pa_stream_connect_playback(s, NULL, NULL,
                               PA_STREAM_INTERPOLATE_TIMING | PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_ADJUST_LATENCY,
                               NULL, NULL);
    while (pa_stream_get_state(s) == PA_STREAM_CREATING) {
        pa_threaded_mainloop_wait(ml);
    }
    return s;
}

/* A context on the running mainloop, waited for until connected or failed. */
static pa_context *connect_context(void) {
    pa_context *c = pa_context_new(pa_threaded_mainloop_get_api(ml), "pulseasync");
    pa_context_set_state_callback(c, on_context, NULL);
    pa_context_connect(c, NULL, PA_CONTEXT_NOFLAGS, NULL);
    while (pa_context_get_state(c) == PA_CONTEXT_CONNECTING) {
        pa_threaded_mainloop_wait(ml);
    }
    return c;
}

/* Half the time, a second corked, the other half, then drained. */
static void play(pa_stream *s, double seconds) {
    play_for(s, seconds / 2.0, "playing");
    wait_for(pa_stream_cork(s, 1, on_success, NULL));
    play_for(s, 1.0, "corked");
    wait_for(pa_stream_cork(s, 0, on_success, NULL));
    play_for(s, seconds / 2.0, "uncorked");
    pa_stream_set_write_callback(s, NULL, NULL);
    wait_for(pa_stream_drain(s, on_success, NULL));
    report(s, "drained");
    printf("pulseasync: %ld underflows (the drain's own one expected)\n", underflows);
}

int main(int argc, char **argv) {
    double seconds = argc > 1 ? atof(argv[1]) : 6.0;
    pa_context *c;
    pa_stream *s = NULL;
    ml = pa_threaded_mainloop_new();
    pa_threaded_mainloop_start(ml);
    pa_threaded_mainloop_lock(ml);
    c = connect_context();
    if (pa_context_get_state(c) != PA_CONTEXT_READY || pa_stream_get_state(s = connect_stream(c)) != PA_STREAM_READY) {
        fprintf(stderr, "pulseasync: %s\n", pa_strerror(pa_context_errno(c)));
        return 1;
    }
    play(s, seconds);
    pa_stream_disconnect(s);
    pa_stream_unref(s);
    pa_context_disconnect(c);
    pa_context_unref(c);
    pa_threaded_mainloop_unlock(ml);
    pa_threaded_mainloop_stop(ml);
    pa_threaded_mainloop_free(ml);
    return 0;
}
