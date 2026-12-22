/* context — PulseAudio's context (plan E3.4): the connection to soundd. There
 * is no socket: connecting checks that soundd's streams area is there and
 * that this program may open it; each stream then takes a slot of its own.
 * A time event looks after the context's streams, every 5 ms while it has
 * any, and a defer event finishes operations as soon as the loop runs. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static const char *device = STREAMS_DEVICE;

const char *rio_pulse_device(void) { return device; }

void rio_pulse_use_device(const char *path) { device = path; }

pa_context *pa_context_new_with_proplist(pa_mainloop_api *mainloop, const char *name, const pa_proplist *proplist) {
    pa_context *c;
    if (mainloop == NULL) {
        return NULL;
    }
    c = calloc(1, sizeof *c);
    if (c == NULL) {
        return NULL;
    }
    c->refs = 1, c->api = mainloop, c->state = PA_CONTEXT_UNCONNECTED, c->next_index = 1;
    c->name = strdup(name != NULL ? name : "rio-pulse"), c->props = pa_proplist_copy(proplist);
    if (c->name == NULL || c->props == NULL) {
        pa_context_unref(c);
        return NULL;
    }
    pa_proplist_sets(c->props, PA_PROP_APPLICATION_NAME, c->name);
    return c;
}

pa_context *pa_context_new(pa_mainloop_api *mainloop, const char *name) {
    return pa_context_new_with_proplist(mainloop, name, NULL);
}

pa_context *pa_context_ref(pa_context *c) {
    c->refs++;
    return c;
}

static void stop_events(pa_context *c) {
    if (c->service != NULL) {
        c->api->time_free(c->service);
    }
    if (c->dispatch != NULL) {
        c->api->defer_free(c->dispatch);
    }
    c->service = NULL, c->dispatch = NULL;
}

void pa_context_unref(pa_context *c) {
    if (c == NULL || --c->refs > 0) {
        return;
    }
    stop_events(c);
    pa_proplist_free(c->props);
    free(c->name);
    free(c);
}

int context_fail(pa_context *c, int error) {
    c->error = error;
    return -1;
}

void context_set_state(pa_context *c, pa_context_state_t st) {
    if (c->state == st) {
        return;
    }
    c->state = st;
    if (c->state_cb.fn.context_notify != NULL) {
        pa_context_ref(c);
        c->state_cb.fn.context_notify(c, c->state_cb.userdata);
        pa_context_unref(c);
    }
}

/* Streams and operations looked after at the loop's next pass. */
void context_kick(pa_context *c) {
    struct timeval now;
    if (c->service != NULL) {
        c->api->time_restart(c->service, pa_gettimeofday(&now));
    }
    if (c->dispatch != NULL) {
        c->api->defer_enable(c->dispatch, 1);
    }
}

void pa_context_set_state_callback(pa_context *c, pa_context_notify_cb_t cb, void *userdata) {
    c->state_cb = (struct callback){.fn.context_notify = cb, .userdata = userdata};
}

void pa_context_set_event_callback(pa_context *c, pa_context_event_cb_t cb, void *userdata) {
    c->event_cb = (struct callback){.fn.context_event = cb, .userdata = userdata};
}

int pa_context_errno(const pa_context *c) { return c != NULL ? c->error : PA_ERR_INVALID; }

int pa_context_is_pending(const pa_context *c) { return c->pending != NULL; }

pa_context_state_t pa_context_get_state(const pa_context *c) { return c->state; }

/* soundd answers, or the context fails with why it does not. */
static void finish_connecting(pa_context *c) {
    if (stream_server_present(rio_pulse_device(), &c->device_rate, &c->period_frames) == 0) {
        context_set_state(c, PA_CONTEXT_READY);
        return;
    }
    context_fail(c, errno == EACCES ? PA_ERR_ACCESS : PA_ERR_CONNECTIONREFUSED);
    context_set_state(c, PA_CONTEXT_FAILED);
}

/* Each of the context's streams looked after, every one held while it is
 * (a callback may let any of them go). */
static void serve_streams(pa_context *c) {
    size_t n = 0, i = 0;
    pa_stream **held;
    for (pa_stream *s = c->streams; s != NULL; s = s->next) {
        n++;
    }
    held = n != 0 ? calloc(n, sizeof *held) : NULL;
    for (pa_stream *s = c->streams; held != NULL && s != NULL; s = s->next) {
        held[i++] = pa_stream_ref(s);
    }
    for (i = 0; held != NULL && i < n; i++) {
        stream_service(held[i]);
        pa_stream_unref(held[i]);
    }
    free(held);
}

static void service(pa_mainloop_api *a, pa_time_event *e, const struct timeval *tv, void *userdata) {
    pa_context *c = userdata;
    struct timeval next;
    (void)a, (void)tv;
    pa_context_ref(c);
    if (c->state == PA_CONTEXT_CONNECTING) {
        finish_connecting(c);
    }
    if (c->state == PA_CONTEXT_READY) {
        serve_streams(c);
        operation_run_pending(c);
    }
    if (c->state == PA_CONTEXT_READY && c->service == e) {
        pa_timeval_add(pa_gettimeofday(&next), c->streams != NULL ? RIO_SERVICE_USEC : RIO_IDLE_USEC);
        c->api->time_restart(e, &next);
    }
    pa_context_unref(c);
}

static void dispatch(pa_mainloop_api *a, pa_defer_event *e, void *userdata) {
    pa_context *c = userdata;
    a->defer_enable(e, 0);
    pa_context_ref(c);
    operation_run_pending(c);
    pa_context_unref(c);
}

int pa_context_connect(pa_context *c, const char *server, pa_context_flags_t flags, const pa_spawn_api *api) {
    struct timeval now;
    (void)server, (void)flags, (void)api; /* one server, never spawned */
    if (c->state != PA_CONTEXT_UNCONNECTED) {
        return context_fail(c, PA_ERR_BADSTATE);
    }
    c->service = c->api->time_new(c->api, pa_gettimeofday(&now), service, c);
    c->dispatch = c->api->defer_new(c->api, dispatch, c);
    c->api->defer_enable(c->dispatch, 0);
    context_set_state(c, PA_CONTEXT_CONNECTING);
    return 0;
}

void pa_context_disconnect(pa_context *c) {
    if (c == NULL || !PA_CONTEXT_IS_GOOD(c->state)) {
        return;
    }
    pa_context_ref(c);
    stop_events(c);
    for (pa_stream *s = c->streams; s != NULL; s = s->next) {
        stream_close_client(s);
    }
    operation_cancel_for(c, NULL);
    context_set_state(c, PA_CONTEXT_TERMINATED);
    for (pa_stream *s = c->streams; s != NULL; s = s->next) {
        stream_set_state(s, PA_STREAM_FAILED);
    }
    pa_context_unref(c);
}

pa_operation *pa_context_drain(pa_context *c, pa_context_notify_cb_t cb, void *userdata) {
    (void)cb, (void)userdata;
    context_fail(c, PA_ERR_NODATA); /* nothing is ever waiting to be sent */
    return NULL;
}

static bool context_succeeds(pa_operation *o) {
    if (o->cb.context_success != NULL) {
        o->cb.context_success(o->context, 1, o->userdata);
    }
    return true;
}

static const struct operation_kind succeed_kind = {.run = context_succeeds};

pa_operation *pa_context_set_name(pa_context *c, const char *name, pa_context_success_cb_t cb, void *userdata) {
    if (name == NULL || c->state != PA_CONTEXT_READY) {
        context_fail(c, name == NULL ? PA_ERR_INVALID : PA_ERR_BADSTATE);
        return NULL;
    }
    pa_proplist_sets(c->props, PA_PROP_APPLICATION_NAME, name);
    return operation_new(c, NULL, &succeed_kind, (union operation_cb){.context_success = cb}, userdata);
}

pa_operation *pa_context_subscribe(pa_context *c, pa_subscription_mask_t m, pa_context_success_cb_t cb,
                                   void *userdata) {
    (void)m; /* the one sink never changes: nothing is ever sent */
    if (c->state != PA_CONTEXT_READY) {
        context_fail(c, PA_ERR_BADSTATE);
        return NULL;
    }
    return operation_new(c, NULL, &succeed_kind, (union operation_cb){.context_success = cb}, userdata);
}

void pa_context_set_subscribe_callback(pa_context *c, pa_context_subscribe_cb_t cb, void *userdata) {
    c->subscribe_cb = (struct callback){.fn.subscribe = cb, .userdata = userdata};
}

const char *pa_context_get_server(const pa_context *c) { return c->state == PA_CONTEXT_READY ? "soundd" : NULL; }

uint32_t pa_context_get_protocol_version(const pa_context *c) {
    (void)c;
    return PA_PROTOCOL_VERSION;
}

uint32_t pa_context_get_server_protocol_version(const pa_context *c) {
    return c->state == PA_CONTEXT_READY ? PA_PROTOCOL_VERSION : PA_INVALID_INDEX;
}

int pa_context_is_local(const pa_context *c) { return c->state == PA_CONTEXT_READY ? 1 : -1; }

uint32_t pa_context_get_index(const pa_context *c) { return c->state == PA_CONTEXT_READY ? 0u : PA_INVALID_INDEX; }

/* A monotonic time as a timeval, marked as such for the loop. */
static struct timeval *rt_timeval(struct timeval *tv, pa_usec_t usec) {
    pa_timeval_store(tv, usec);
    tv->tv_usec = (suseconds_t)((unsigned long)tv->tv_usec | RIO_TIMEVAL_RTCLOCK);
    return tv;
}

pa_time_event *pa_context_rttime_new(const pa_context *c, pa_usec_t usec, pa_time_event_cb_t cb, void *userdata) {
    struct timeval tv;
    return c->api->time_new(c->api, usec == PA_USEC_INVALID ? NULL : rt_timeval(&tv, usec), cb, userdata);
}

void pa_context_rttime_restart(const pa_context *c, pa_time_event *e, pa_usec_t usec) {
    struct timeval tv;
    c->api->time_restart(e, usec == PA_USEC_INVALID ? NULL : rt_timeval(&tv, usec));
}

size_t pa_context_get_tile_size(const pa_context *c, const pa_sample_spec *ss) {
    size_t frame = pa_frame_size(ss);
    (void)c;
    return frame == 0 ? (size_t)-1 : 65536u / frame * frame;
}
