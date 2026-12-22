/* The simple API onto soundd's streams (plan E3.4). A pa_simple is one
 * stream: its frames converted to signed 16-bit (the first two channels) and
 * written into a slot of core.servers.audio.playback; the program must be a
 * member of that area's policy entry. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <pulse/error.h>
#include <pulse/simple.h>

#include "convert.h"
#include "stream_client.h"

#define CHUNK_FRAMES 1024u
#define DRAIN_SECONDS 2.0

struct pa_simple {
    struct stream_client stream;
    pa_sample_spec spec;
    uint32_t out_channels;
    size_t frame;
    uint8_t partial[PA_CHANNELS_MAX * 4u]; /* a frame's start a write ended inside */
    size_t partial_bytes;
};

static void set_error(int *error, int code) {
    if (error != NULL) {
        *error = code;
    }
}

/* soundd's answer to an open, as PulseAudio's codes. */
static int error_of_errno(int e) {
    return e == EACCES ? PA_ERR_ACCESS : e == EBUSY ? PA_ERR_BUSY : e == EINVAL ? PA_ERR_NOTSUPPORTED
                                                                                : PA_ERR_CONNECTIONREFUSED;
}

pa_simple *pa_simple_new(const char *server, const char *name, pa_stream_direction_t dir, const char *dev,
                         const char *stream_name, const pa_sample_spec *ss, const pa_channel_map *map,
                         const pa_buffer_attr *attr, int *error) {
    pa_simple *s;
    (void)server, (void)name, (void)dev, (void)stream_name, (void)map, (void)attr;
    if (!pa_sample_spec_valid(ss)) {
        set_error(error, PA_ERR_INVALID);
        return NULL;
    }
    if (dir != PA_STREAM_PLAYBACK) {
        set_error(error, PA_ERR_NOTSUPPORTED); /* the board has no capture path */
        return NULL;
    }
    s = calloc(1, sizeof *s);
    if (s == NULL) {
        set_error(error, PA_ERR_INTERNAL);
        return NULL;
    }
    s->spec = *ss, s->frame = pa_frame_size(ss), s->out_channels = ss->channels >= 2 ? 2u : 1u;
    if (stream_open(&s->stream, STREAMS_DEVICE, ss->rate, s->out_channels, 1.0f) != 0) {
        set_error(error, error_of_errno(errno));
        free(s);
        return NULL;
    }
    return s;
}

/* Whole frames converted and written, a chunk at a time. */
static int write_frames(pa_simple *s, const uint8_t *data, size_t frames) {
    int16_t out[CHUNK_FRAMES * 2u];
    while (frames > 0) {
        size_t n = frames < CHUNK_FRAMES ? frames : CHUNK_FRAMES;
        convert_frames(&s->spec, data, n, out, s->out_channels);
        if (stream_write(&s->stream, out, (uint32_t)n) != 0) {
            return -1;
        }
        data += n * s->frame, frames -= n;
    }
    return 0;
}

/* A frame begun by the last write finished from this one's first bytes. */
static size_t finish_partial(pa_simple *s, const uint8_t **data, size_t *bytes) {
    size_t take = s->frame - s->partial_bytes;
    if (s->partial_bytes == 0) {
        return 0;
    }
    take = take < *bytes ? take : *bytes;
    memcpy(s->partial + s->partial_bytes, *data, take);
    s->partial_bytes += take, *data += take, *bytes -= take;
    return s->partial_bytes == s->frame ? 1u : 0u;
}

int pa_simple_write(pa_simple *s, const void *data, size_t bytes, int *error) {
    const uint8_t *p = data;
    size_t whole;
    if (s == NULL || (data == NULL && bytes != 0)) {
        set_error(error, PA_ERR_INVALID);
        return -1;
    }
    if (finish_partial(s, &p, &bytes) == 1u) {
        s->partial_bytes = 0;
        if (write_frames(s, s->partial, 1) != 0) {
            set_error(error, PA_ERR_CONNECTIONTERMINATED);
            return -1;
        }
    }
    whole = bytes / s->frame;
    if (write_frames(s, p, whole) != 0) {
        set_error(error, PA_ERR_CONNECTIONTERMINATED);
        return -1;
    }
    memcpy(s->partial + s->partial_bytes, p + whole * s->frame, bytes - whole * s->frame);
    s->partial_bytes += bytes - whole * s->frame;
    return 0;
}

int pa_simple_drain(pa_simple *s, int *error) {
    if (s == NULL) {
        set_error(error, PA_ERR_INVALID);
        return -1;
    }
    stream_drain(&s->stream, DRAIN_SECONDS);
    return 0;
}

int pa_simple_read(pa_simple *s, void *data, size_t bytes, int *error) {
    (void)s, (void)data, (void)bytes;
    set_error(error, PA_ERR_NOTSUPPORTED);
    return -1;
}

/* What is written and not yet taken by soundd, as time. */
pa_usec_t pa_simple_get_latency(pa_simple *s, int *error) {
    uint32_t queued;
    if (s == NULL) {
        set_error(error, PA_ERR_INVALID);
        return (pa_usec_t)-1;
    }
    queued = atomic_load(&s->stream.slot->written) - atomic_load(&s->stream.slot->read);
    return (pa_usec_t)queued * 1000000u / s->spec.rate;
}

/* Frames soundd holds are its to play; what this side holds is let go. */
int pa_simple_flush(pa_simple *s, int *error) {
    if (s == NULL) {
        set_error(error, PA_ERR_INVALID);
        return -1;
    }
    s->partial_bytes = 0;
    return 0;
}

void pa_simple_free(pa_simple *s) {
    if (s != NULL) {
        stream_close(&s->stream);
        free(s);
    }
}
