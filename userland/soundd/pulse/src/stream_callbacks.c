/* stream_callbacks — the callbacks a program sets on a stream (plan E3.4). */
#include "internal.h"

static void set_notify(struct callback *at, pa_stream_notify_cb_t cb, void *userdata) {
    *at = (struct callback){.fn.notify = cb, .userdata = userdata};
}

static void set_request(struct callback *at, pa_stream_request_cb_t cb, void *userdata) {
    *at = (struct callback){.fn.request = cb, .userdata = userdata};
}

void pa_stream_set_state_callback(pa_stream *s, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&s->state_cb, cb, userdata);
}

void pa_stream_set_write_callback(pa_stream *p, pa_stream_request_cb_t cb, void *userdata) {
    set_request(&p->write_cb, cb, userdata);
}

void pa_stream_set_read_callback(pa_stream *p, pa_stream_request_cb_t cb, void *userdata) {
    set_request(&p->read_cb, cb, userdata);
}

void pa_stream_set_overflow_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->overflow_cb, cb, userdata);
}

void pa_stream_set_underflow_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->underflow_cb, cb, userdata);
}

void pa_stream_set_started_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->started_cb, cb, userdata);
}

void pa_stream_set_latency_update_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->latency_cb, cb, userdata);
}

void pa_stream_set_moved_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->moved_cb, cb, userdata);
}

void pa_stream_set_suspended_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->suspended_cb, cb, userdata);
}

void pa_stream_set_event_callback(pa_stream *p, pa_stream_event_cb_t cb, void *userdata) {
    p->event_cb = (struct callback){.fn.event = cb, .userdata = userdata};
}

void pa_stream_set_buffer_attr_callback(pa_stream *p, pa_stream_notify_cb_t cb, void *userdata) {
    set_notify(&p->buffer_attr_cb, cb, userdata);
}

int64_t pa_stream_get_underflow_index(const pa_stream *p) { return p->underflowed ? p->written_bytes : -1; }
