/* stream — PulseAudio's streams (plan E3.4): made, connected, let go. A
 * playback stream becomes a slot of soundd's streams area once the context's
 * service gets to it (connecting is asynchronous, as PulseAudio's is). */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

#define DEFAULT_TLENGTH_USEC 250000u
#define MIN_TLENGTH_USEC 20000u
#define MAX_TLENGTH_USEC 2000000u
#define DEFAULT_MAXLENGTH (4u * 1024u * 1024u)

static pa_stream *made(pa_context *c, const char *name, const pa_sample_spec *ss, const pa_channel_map *map,
                       pa_proplist *p) {
    pa_stream *s = calloc(1, sizeof *s);
    if (s == NULL) {
        return NULL;
    }
    s->refs = 1, s->context = pa_context_ref(c), s->state = PA_STREAM_UNCONNECTED, s->index = c->next_index++;
    s->spec = *ss, s->frame = pa_frame_size(ss), s->out_channels = ss->channels >= 2 ? 2u : 1u;
    s->name = strdup(name != NULL ? name : "stream"), s->props = pa_proplist_copy(p), s->format = pa_format_info_new();
    if (map != NULL) {
        s->map = *map;
    } else {
        pa_channel_map_init_extend(&s->map, ss->channels, PA_CHANNEL_MAP_DEFAULT);
    }
    pa_cvolume_reset(&s->volume, ss->channels);
    s->next = c->streams, c->streams = s;
    if (s->name == NULL || s->props == NULL || s->format == NULL) {
        pa_stream_unref(s);
        return NULL;
    }
    s->format->encoding = PA_ENCODING_PCM;
    pa_format_info_set_sample_format(s->format, ss->format);
    pa_format_info_set_rate(s->format, (int)ss->rate);
    pa_format_info_set_channels(s->format, ss->channels);
    return s;
}

pa_stream *pa_stream_new_with_proplist(pa_context *c, const char *name, const pa_sample_spec *ss,
                                       const pa_channel_map *map, pa_proplist *p) {
    pa_stream *s;
    if (c == NULL || !pa_sample_spec_valid(ss) || (map != NULL && !pa_channel_map_compatible(map, ss))) {
        if (c != NULL) {
            context_fail(c, PA_ERR_INVALID);
        }
        return NULL;
    }
    s = made(c, name, ss, map, p);
    if (s == NULL) {
        context_fail(c, PA_ERR_INTERNAL);
    }
    return s;
}

pa_stream *pa_stream_new(pa_context *c, const char *name, const pa_sample_spec *ss, const pa_channel_map *map) {
    return pa_stream_new_with_proplist(c, name, ss, map, NULL);
}

pa_stream *pa_stream_new_extended(pa_context *c, const char *name, pa_format_info *const *formats,
                                  unsigned int n_formats, pa_proplist *p) {
    pa_sample_spec ss;
    pa_channel_map map;
    for (unsigned i = 0; formats != NULL && i < n_formats; i++) {
        if (pa_format_info_to_sample_spec(formats[i], &ss, &map) == 0) {
            return pa_stream_new_with_proplist(c, name, &ss, &map, p);
        }
    }
    context_fail(c, PA_ERR_NOTSUPPORTED); /* PCM only: no passthrough here */
    return NULL;
}

pa_stream *pa_stream_ref(pa_stream *s) {
    s->refs++;
    return s;
}

static void unlink_from(pa_context *c, const pa_stream *s) {
    for (pa_stream **at = &c->streams; *at != NULL; at = &(*at)->next) {
        if (*at == s) {
            *at = s->next;
            return;
        }
    }
}

void pa_stream_unref(pa_stream *s) {
    if (s == NULL || --s->refs > 0) {
        return;
    }
    stream_close_client(s);
    unlink_from(s->context, s);
    free(s->pending);
    free(s->write_buffer);
    pa_format_info_free(s->format);
    pa_proplist_free(s->props);
    free(s->name);
    pa_context_unref(s->context);
    free(s);
}

void stream_close_client(pa_stream *s) {
    if (s->open) {
        stream_close(&s->client);
        s->open = false;
    }
}

void notify(const struct callback *cb, pa_stream *s) {
    if (cb->fn.notify != NULL) {
        pa_stream_ref(s);
        cb->fn.notify(s, cb->userdata);
        pa_stream_unref(s);
    }
}

void stream_set_state(pa_stream *s, pa_stream_state_t st) {
    if (s->state != st) {
        s->state = st;
        notify(&s->state_cb, s);
    }
}

pa_stream_state_t pa_stream_get_state(const pa_stream *p) { return p->state; }

pa_context *pa_stream_get_context(const pa_stream *p) { return p->context; }

uint32_t pa_stream_get_index(const pa_stream *s) { return s->index; }

uint32_t pa_stream_get_device_index(const pa_stream *s) { return s->state == PA_STREAM_READY ? 0u : PA_INVALID_INDEX; }

const char *pa_stream_get_device_name(const pa_stream *s) {
    return s->state == PA_STREAM_READY ? RIO_SINK_NAME : NULL;
}

int pa_stream_is_suspended(const pa_stream *s) { return s->state == PA_STREAM_READY ? 0 : -PA_ERR_BADSTATE; }

int pa_stream_is_corked(const pa_stream *s) { return s->state == PA_STREAM_READY ? s->corked : -PA_ERR_BADSTATE; }

/* A buffer metric the program asked for, or the default for "any". */
static uint32_t or_default(uint32_t asked, uint32_t fallback) {
    return asked == (uint32_t)-1 || asked == 0 ? fallback : asked;
}

static uint32_t clamp_frames(const pa_stream *s, uint64_t bytes, uint64_t low, uint64_t high) {
    bytes = bytes < low ? low : bytes > high ? high : bytes;
    return (uint32_t)(bytes - bytes % s->frame);
}

void stream_fill_buffer_attr(pa_stream *s, const pa_buffer_attr *asked) {
    static const pa_buffer_attr any = {(uint32_t)-1, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1};
    uint64_t low = pa_usec_to_bytes(MIN_TLENGTH_USEC, &s->spec), high = pa_usec_to_bytes(MAX_TLENGTH_USEC, &s->spec);
    pa_buffer_attr *a = &s->attr;
    asked = asked != NULL ? asked : &any;
    a->tlength = clamp_frames(s, or_default(asked->tlength, (uint32_t)pa_usec_to_bytes(DEFAULT_TLENGTH_USEC, &s->spec)),
                              low, high);
    a->minreq = clamp_frames(s, or_default(asked->minreq, a->tlength / 4u), s->frame, a->tlength / 2u);
    a->prebuf = clamp_frames(s, or_default(asked->prebuf, a->tlength), 0, a->tlength);
    a->maxlength = clamp_frames(s, or_default(asked->maxlength, DEFAULT_MAXLENGTH), a->tlength, UINT32_MAX / 2u);
    a->fragsize = (uint32_t)-1;
}

/* soundd plays the jack only: a device name is that one's, or none. */
static bool names_our_sink(const char *dev) {
    return dev == NULL || dev[0] == '\0' || strcmp(dev, RIO_SINK_NAME) == 0 || strcmp(dev, "@DEFAULT_SINK@") == 0;
}

int pa_stream_connect_playback(pa_stream *s, const char *dev, const pa_buffer_attr *attr, pa_stream_flags_t flags,
                               const pa_cvolume *volume, pa_stream *sync_stream) {
    (void)sync_stream; /* every stream starts at once: nothing to synchronise with */
    if (s->state != PA_STREAM_UNCONNECTED || s->context->state != PA_CONTEXT_READY) {
        return context_fail(s->context, PA_ERR_BADSTATE);
    }
    if (!names_our_sink(dev)) {
        return context_fail(s->context, PA_ERR_NOENTITY);
    }
    if (volume != NULL && pa_cvolume_valid(volume)) {
        s->volume = *volume;
    }
    s->direction = PA_STREAM_PLAYBACK, s->flags = flags;
    s->corked = (flags & PA_STREAM_START_CORKED) != 0, s->muted = (flags & PA_STREAM_START_MUTED) != 0;
    stream_fill_buffer_attr(s, attr);
    stream_set_state(s, PA_STREAM_CREATING);
    context_kick(s->context);
    return 0;
}

int pa_stream_connect_record(pa_stream *s, const char *dev, const pa_buffer_attr *attr, pa_stream_flags_t flags) {
    (void)dev, (void)attr, (void)flags;
    return context_fail(s->context, PA_ERR_NOTSUPPORTED); /* the board has no capture path */
}

int pa_stream_disconnect(pa_stream *s) {
    if (!PA_STREAM_IS_GOOD(s->state)) {
        return context_fail(s->context, PA_ERR_BADSTATE);
    }
    pa_stream_ref(s);
    stream_close_client(s);
    operation_cancel_for(s->context, s);
    stream_set_state(s, PA_STREAM_TERMINATED);
    pa_stream_unref(s);
    return 0;
}

const pa_sample_spec *pa_stream_get_sample_spec(pa_stream *s) { return &s->spec; }

const pa_channel_map *pa_stream_get_channel_map(pa_stream *s) { return &s->map; }

const pa_format_info *pa_stream_get_format_info(const pa_stream *s) { return s->format; }

const pa_buffer_attr *pa_stream_get_buffer_attr(pa_stream *s) {
    return s->state == PA_STREAM_READY ? &s->attr : NULL;
}

void stream_apply_volume(pa_stream *s) {
    double gain = s->muted ? 0.0 : pa_sw_volume_to_linear(pa_cvolume_avg(&s->volume));
    if (s->open) {
        s->client.slot->gain = gain > 1.0 ? 1.0f : (float)gain; /* soundd's gain stops at unity */
    }
}
