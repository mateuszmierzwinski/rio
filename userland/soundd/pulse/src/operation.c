/* operation — PulseAudio's operations (plan E3.4): a request a program made,
 * finished by the loop, never inside the call that made it. The context's
 * pending list holds a reference to each until it is done or cancelled; only
 * operation_run_pending takes them off it, so a callback may finish or cancel
 * any operation, and start new ones. */
#include <stdlib.h>

#include "internal.h"

static void set_state(pa_operation *o, pa_operation_state_t st) {
    if (o->state != PA_OPERATION_RUNNING) {
        return;
    }
    o->state = st;
    if (o->state_cb != NULL) {
        o->state_cb(o, o->state_userdata);
    }
}

static void append(pa_context *c, pa_operation *o) {
    pa_operation **at = &c->pending;
    while (*at != NULL) {
        at = &(*at)->next;
    }
    o->next = NULL, *at = o;
}

pa_operation *operation_new(pa_context *c, pa_stream *s, const struct operation_kind *kind, union operation_cb cb,
                            void *userdata) {
    pa_operation *o = calloc(1, sizeof *o);
    if (o == NULL) {
        context_fail(c, PA_ERR_INTERNAL);
        return NULL;
    }
    o->refs = 2; /* the pending list's and the caller's */
    o->state = PA_OPERATION_RUNNING, o->kind = kind, o->cb = cb, o->userdata = userdata;
    o->context = pa_context_ref(c), o->stream = s != NULL ? pa_stream_ref(s) : NULL;
    append(c, o);
    context_kick(c);
    return o;
}

void operation_finish(pa_operation *o) { set_state(o, PA_OPERATION_DONE); }

void operation_cancel_for(pa_context *c, const pa_stream *s) {
    for (pa_operation *o = c->pending; o != NULL; o = o->next) {
        if (s == NULL || o->stream == s) {
            set_state(o, PA_OPERATION_CANCELLED);
        }
    }
}

/* An operation whose stream or context has gone away is cancelled (one
 * still waiting in a list run_pending has taken is caught here). */
static bool orphaned(const pa_operation *o) {
    return !PA_CONTEXT_IS_GOOD(o->context->state) || (o->stream != NULL && !PA_STREAM_IS_GOOD(o->stream->state));
}

void operation_run_pending(pa_context *c) {
    pa_operation *list = c->pending;
    c->pending = NULL;
    while (list != NULL) {
        pa_operation *o = list;
        list = o->next;
        if (orphaned(o)) {
            set_state(o, PA_OPERATION_CANCELLED);
        }
        if (o->state == PA_OPERATION_RUNNING && o->kind->run(o)) {
            operation_finish(o);
        }
        if (o->state == PA_OPERATION_RUNNING) {
            append(c, o);
        } else {
            pa_operation_unref(o);
        }
    }
}

pa_operation *pa_operation_ref(pa_operation *o) {
    o->refs++;
    return o;
}

void pa_operation_unref(pa_operation *o) {
    if (o == NULL || --o->refs > 0) {
        return;
    }
    if (o->stream != NULL) {
        pa_stream_unref(o->stream);
    }
    pa_context_unref(o->context);
    free(o->name);
    free(o);
}

void pa_operation_cancel(pa_operation *o) { set_state(o, PA_OPERATION_CANCELLED); }

pa_operation_state_t pa_operation_get_state(const pa_operation *o) { return o->state; }

void pa_operation_set_state_callback(pa_operation *o, pa_operation_notify_cb_t cb, void *userdata) {
    o->state_cb = cb, o->state_userdata = userdata;
}
