/* stream_write — a program's samples into soundd (plan E3.4): converted to
 * signed 16-bit (the first two channels), put into the stream's slot where
 * the ring has room, and held here (up to the stream's maxlength) where it
 * has not yet; the service moves what is held on as soundd takes frames. */
#include <stdlib.h>
#include <string.h>

#include "convert.h"
#include "internal.h"

#define DEFAULT_WRITE_BYTES 65536u

uint32_t stream_unplayed_frames(const pa_stream *s) {
    return (s->open ? stream_queued(&s->client) : 0u) + s->pending_frames;
}

void stream_push_pending(pa_stream *s) {
    uint32_t done;
    if (!s->open || s->pending_frames == 0) {
        return;
    }
    done = stream_write_some(&s->client, s->pending, s->pending_frames);
    s->pending_frames -= done;
    memmove(s->pending, s->pending + (size_t)done * s->out_channels,
            (size_t)s->pending_frames * s->out_channels * sizeof *s->pending);
}

/* Room in the held buffer for `frames` more; false past maxlength or memory. */
static bool room_for(pa_stream *s, uint32_t frames) {
    uint64_t want = (uint64_t)s->pending_frames + frames;
    int16_t *grown;
    if (want * s->frame > s->attr.maxlength) {
        return false;
    }
    if (want <= s->pending_cap) {
        return true;
    }
    want = want < 2u * (uint64_t)s->pending_cap ? 2u * (uint64_t)s->pending_cap : want;
    grown = realloc(s->pending, (size_t)want * s->out_channels * sizeof *grown);
    if (grown == NULL) {
        return false;
    }
    s->pending = grown, s->pending_cap = (uint32_t)want;
    return true;
}

/* 0, or the PA error that refuses this write. */
static int refusal(const pa_stream *p, const void *data, size_t nbytes, int64_t offset, pa_seek_mode_t seek) {
    if (p->state != PA_STREAM_READY || p->direction != PA_STREAM_PLAYBACK) {
        return PA_ERR_BADSTATE;
    }
    if (data == NULL || nbytes % p->frame != 0) {
        return PA_ERR_INVALID;
    }
    if (seek != PA_SEEK_RELATIVE || offset != 0) {
        return PA_ERR_NOTSUPPORTED; /* a stream is written in order only */
    }
    return nbytes / p->frame > UINT32_MAX / 4u ? PA_ERR_TOOLARGE : 0;
}

/* Frames a refusal has already passed: converted, held, pushed on. */
static int write_frames(pa_stream *p, const void *data, size_t nbytes) {
    uint32_t frames = (uint32_t)(nbytes / p->frame);
    if (!room_for(p, frames)) {
        return context_fail(p->context, PA_ERR_TOOLARGE);
    }
    convert_frames(&p->spec, data, frames, p->pending + (size_t)p->pending_frames * p->out_channels, p->out_channels);
    p->pending_frames += frames, p->frames_written += frames;
    p->written_bytes += (int64_t)nbytes, p->since_underrun += (int64_t)nbytes;
    p->had_data = true, p->underflowed = false;
    stream_push_pending(p);
    return 0;
}

int pa_stream_write_ext_free(pa_stream *p, const void *data, size_t nbytes, pa_free_cb_t free_cb, void *free_cb_data,
                             int64_t offset, pa_seek_mode_t seek) {
    int error = refusal(p, data, nbytes, offset, seek), r;
    if (error != 0) {
        return context_fail(p->context, error);
    }
    r = nbytes == 0 ? 0 : write_frames(p, data, nbytes);
    if (r == 0 && free_cb != NULL) { /* refused, the data stays the program's */
        free_cb(free_cb_data);
    }
    return r;
}

int pa_stream_write(pa_stream *p, const void *data, size_t nbytes, pa_free_cb_t free_cb, int64_t offset,
                    pa_seek_mode_t seek) {
    return pa_stream_write_ext_free(p, data, nbytes, free_cb, (void *)data, offset, seek);
}

int pa_stream_begin_write(pa_stream *p, void **data, size_t *nbytes) {
    size_t want;
    void *grown;
    if (p->state != PA_STREAM_READY || data == NULL || nbytes == NULL) {
        return context_fail(p->context, data == NULL || nbytes == NULL ? PA_ERR_INVALID : PA_ERR_BADSTATE);
    }
    want = *nbytes == (size_t)-1 || *nbytes == 0 ? DEFAULT_WRITE_BYTES : *nbytes;
    want = want - want % p->frame != 0 ? want - want % p->frame : p->frame;
    if (want > p->write_buffer_size) {
        grown = realloc(p->write_buffer, want);
        if (grown == NULL) {
            return context_fail(p->context, PA_ERR_INTERNAL);
        }
        p->write_buffer = grown, p->write_buffer_size = want;
    }
    *data = p->write_buffer, *nbytes = want;
    return 0;
}

int pa_stream_cancel_write(pa_stream *p) {
    return p->state == PA_STREAM_READY ? 0 : context_fail(p->context, PA_ERR_BADSTATE);
}

size_t pa_stream_writable_size(const pa_stream *p) {
    uint64_t held;
    if (p->state != PA_STREAM_READY || p->direction != PA_STREAM_PLAYBACK) {
        context_fail(p->context, PA_ERR_BADSTATE);
        return (size_t)-1;
    }
    held = (uint64_t)stream_unplayed_frames(p) * p->frame;
    return held >= p->attr.tlength ? 0u : (size_t)(p->attr.tlength - held);
}

size_t pa_stream_readable_size(const pa_stream *p) {
    context_fail(p->context, PA_ERR_BADSTATE); /* no stream records here */
    return (size_t)-1;
}

int pa_stream_peek(pa_stream *p, const void **data, size_t *nbytes) {
    (void)data, (void)nbytes;
    return context_fail(p->context, PA_ERR_BADSTATE);
}

int pa_stream_drop(pa_stream *p) { return context_fail(p->context, PA_ERR_BADSTATE); }
