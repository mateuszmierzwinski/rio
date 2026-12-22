/* stream_ops — what a program asks of a connected stream (plan E3.4): cork,
 * flush, drain and the rest, each an operation the loop finishes. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static bool report(pa_operation *o, int success) {
    if (o->cb.stream_success != NULL) {
        o->cb.stream_success(o->stream, success, o->userdata);
    }
    return true;
}

static bool succeed(pa_operation *o) { return report(o, 1); }

static bool cork(pa_operation *o) {
    pa_stream *s = o->stream;
    s->corked = o->flag != 0;
    if (s->open) {
        stream_pause(&s->client, s->corked);
    }
    return report(o, 1);
}

/* What is held here dropped now; what soundd holds, at its next period. */
static bool flush(pa_operation *o) {
    pa_stream *s = o->stream;
    s->pending_frames = 0;
    if (s->open) {
        stream_flush(&s->client);
    }
    return report(o, 1);
}

/* Finished once soundd has taken every frame (asked again until then). */
static bool drained(pa_operation *o) {
    return stream_unplayed_frames(o->stream) == 0 ? report(o, 1) : false;
}

static bool rename_stream(pa_operation *o) {
    char *name = o->name;
    o->name = o->stream->name, o->stream->name = name; /* the old one is freed with the operation */
    return report(o, 1);
}

static bool resize(pa_operation *o) {
    stream_fill_buffer_attr(o->stream, &o->attr);
    return report(o, 1);
}

static bool retime(pa_operation *o) {
    pa_stream *s = o->stream;
    s->spec.rate = o->rate;
    if (s->open) {
        s->client.slot->rate = o->rate; /* soundd makes a new resampler at its next period */
    }
    pa_format_info_set_rate(s->format, (int)o->rate);
    return report(o, 1);
}

static const struct operation_kind cork_kind = {.run = cork}, flush_kind = {.run = flush},
                                   drain_kind = {.run = drained}, succeed_kind = {.run = succeed},
                                   rename_kind = {.run = rename_stream}, resize_kind = {.run = resize},
                                   retime_kind = {.run = retime};

/* An operation on a connected stream; NULL with the context's error if it is not. */
static pa_operation *ask(pa_stream *s, const struct operation_kind *kind, pa_stream_success_cb_t cb, void *userdata) {
    if (s->state != PA_STREAM_READY) {
        context_fail(s->context, PA_ERR_BADSTATE);
        return NULL;
    }
    return operation_new(s->context, s, kind, (union operation_cb){.stream_success = cb}, userdata);
}

pa_operation *pa_stream_cork(pa_stream *s, int b, pa_stream_success_cb_t cb, void *userdata) {
    pa_operation *o = ask(s, &cork_kind, cb, userdata);
    if (o != NULL) {
        o->flag = b != 0;
    }
    return o;
}

pa_operation *pa_stream_flush(pa_stream *s, pa_stream_success_cb_t cb, void *userdata) {
    return ask(s, &flush_kind, cb, userdata);
}

pa_operation *pa_stream_drain(pa_stream *s, pa_stream_success_cb_t cb, void *userdata) {
    return ask(s, &drain_kind, cb, userdata);
}

/* soundd starts every stream at once: there is no prebuffering to start or end. */
pa_operation *pa_stream_prebuf(pa_stream *s, pa_stream_success_cb_t cb, void *userdata) {
    return ask(s, &succeed_kind, cb, userdata);
}

pa_operation *pa_stream_trigger(pa_stream *s, pa_stream_success_cb_t cb, void *userdata) {
    return ask(s, &succeed_kind, cb, userdata);
}

pa_operation *pa_stream_set_name(pa_stream *s, const char *name, pa_stream_success_cb_t cb, void *userdata) {
    pa_operation *o = name != NULL ? ask(s, &rename_kind, cb, userdata) : NULL;
    if (name == NULL) {
        context_fail(s->context, PA_ERR_INVALID);
    } else if (o != NULL) {
        o->name = strdup(name);
    }
    if (o != NULL && o->name == NULL) {
        pa_operation_cancel(o);
    }
    return o;
}

pa_operation *pa_stream_set_buffer_attr(pa_stream *s, const pa_buffer_attr *attr, pa_stream_success_cb_t cb,
                                        void *userdata) {
    pa_operation *o = attr != NULL ? ask(s, &resize_kind, cb, userdata) : NULL;
    if (attr == NULL) {
        context_fail(s->context, PA_ERR_INVALID);
    } else if (o != NULL) {
        o->attr = *attr;
    }
    return o;
}

pa_operation *pa_stream_update_sample_rate(pa_stream *s, uint32_t rate, pa_stream_success_cb_t cb, void *userdata) {
    pa_operation *o;
    if ((s->flags & PA_STREAM_VARIABLE_RATE) == 0 || rate < 8000u || rate > 192000u) {
        context_fail(s->context, (s->flags & PA_STREAM_VARIABLE_RATE) == 0 ? PA_ERR_BADSTATE : PA_ERR_INVALID);
        return NULL;
    }
    o = ask(s, &retime_kind, cb, userdata);
    if (o != NULL) {
        o->rate = rate;
    }
    return o;
}

pa_operation *pa_stream_proplist_update(pa_stream *s, pa_update_mode_t mode, pa_proplist *p, pa_stream_success_cb_t cb,
                                        void *userdata) {
    pa_operation *o = ask(s, &succeed_kind, cb, userdata);
    if (o != NULL) {
        pa_proplist_update(s->props, mode, p);
    }
    return o;
}
