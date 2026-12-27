/* introspect — what the server, its sink and its sink inputs are (plan
 * E3.4). soundd has one sink, the board's jack (rio.jack, stereo at the
 * device's rate) and no source; a sink input is one of this context's
 * playback streams, its volume the gain soundd applies to its slot. */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "internal.h"

/* What a sink info points into, kept alive for the callback. */
struct sink_parts {
    pa_sink_port_info port;
    pa_sink_port_info *ports[1];
    pa_format_info *format;
    pa_format_info *formats[1];
    pa_proplist *props;
};

static pa_usec_t device_usec(const pa_context *c) {
    return c->device_rate == 0 ? 0u : (pa_usec_t)c->period_frames * 2u * PA_USEC_PER_SEC / c->device_rate;
}

static void sink_spec(const pa_context *c, pa_sample_spec *ss, pa_channel_map *map) {
    *ss = (pa_sample_spec){PA_SAMPLE_S16LE, c->device_rate, 2};
    pa_channel_map_init_stereo(map);
}

static void make_parts(struct sink_parts *p, const pa_context *c) {
    p->port = (pa_sink_port_info){.name = "analog-output", .description = "Headphone jack", .priority = 1,
                                  .available = PA_PORT_AVAILABLE_YES};
    p->ports[0] = &p->port;
    p->format = pa_format_info_new();
    if (p->format != NULL) {
        p->format->encoding = PA_ENCODING_PCM;
        pa_format_info_set_rate(p->format, (int)c->device_rate);
    }
    p->formats[0] = p->format;
    p->props = pa_proplist_new();
    pa_proplist_sets(p->props, PA_PROP_DEVICE_DESCRIPTION, "Headphone jack");
    pa_proplist_sets(p->props, PA_PROP_DEVICE_CLASS, "sound");
    pa_proplist_sets(p->props, PA_PROP_DEVICE_VENDOR_NAME, "StarFive");
    pa_proplist_sets(p->props, PA_PROP_DEVICE_FORM_FACTOR, "headphone");
}

static void drop_parts(struct sink_parts *p) {
    pa_format_info_free(p->format);
    pa_proplist_free(p->props);
}

static void fill_sink(pa_sink_info *i, const pa_context *c, struct sink_parts *p) {
    memset(i, 0, sizeof *i);
    i->name = RIO_SINK_NAME, i->index = 0, i->description = "Headphone jack";
    sink_spec(c, &i->sample_spec, &i->channel_map);
    i->owner_module = PA_INVALID_INDEX, i->monitor_source = PA_INVALID_INDEX, i->card = PA_INVALID_INDEX;
    pa_cvolume_reset(&i->volume, 2);
    i->latency = i->configured_latency = device_usec(c);
    i->driver = "soundd", i->flags = PA_SINK_LATENCY | PA_SINK_HARDWARE | PA_SINK_DECIBEL_VOLUME;
    i->proplist = p->props, i->base_volume = PA_VOLUME_NORM, i->state = PA_SINK_RUNNING;
    i->n_volume_steps = PA_VOLUME_NORM + 1u, i->n_ports = 1, i->ports = p->ports, i->active_port = &p->port;
    i->n_formats = p->format != NULL ? 1u : 0u, i->formats = p->formats;
}

/* The sink, if the operation's name (or index) is the one sink's. */
static bool names_the_sink(const pa_operation *o) {
    if (o->name == NULL) {
        return o->index == 0 || o->index == PA_INVALID_INDEX;
    }
    return o->name[0] == '\0' || strcmp(o->name, RIO_SINK_NAME) == 0 || strcmp(o->name, "@DEFAULT_SINK@") == 0;
}

static bool tell_sinks(pa_operation *o) {
    pa_sink_info i;
    struct sink_parts parts;
    if (o->cb.sink_info == NULL) {
        return true;
    }
    if (!names_the_sink(o)) {
        context_fail(o->context, PA_ERR_NOENTITY);
        o->cb.sink_info(o->context, NULL, -1, o->userdata);
        return true;
    }
    make_parts(&parts, o->context);
    fill_sink(&i, o->context, &parts);
    o->cb.sink_info(o->context, &i, 0, o->userdata);
    o->cb.sink_info(o->context, NULL, 1, o->userdata);
    drop_parts(&parts);
    return true;
}

static bool tell_sources(pa_operation *o) {
    if (o->cb.source_info != NULL) {
        if (o->name != NULL) {
            context_fail(o->context, PA_ERR_NOENTITY);
        }
        o->cb.source_info(o->context, NULL, o->name != NULL ? -1 : 1, o->userdata);
    }
    return true;
}

static bool tell_server(pa_operation *o) {
    char host[256] = "rio";
    const char *user = getenv("USER");
    pa_server_info i = {.user_name = user != NULL ? user : "root", .host_name = host,
                        .server_version = pa_get_library_version(), .server_name = "soundd (RIO)",
                        .default_sink_name = RIO_SINK_NAME, .default_source_name = RIO_SOURCE_NAME,
                        .cookie = 0x52494f00u};
    gethostname(host, sizeof host - 1u);
    sink_spec(o->context, &i.sample_spec, &i.channel_map);
    if (o->cb.server_info != NULL) {
        o->cb.server_info(o->context, &i, o->userdata);
    }
    return true;
}

static const struct operation_kind sinks_kind = {.run = tell_sinks};
static const struct operation_kind sources_kind = {.run = tell_sources};
static const struct operation_kind server_kind = {.run = tell_server};

/* An introspection request, refused unless the context is connected. */
static pa_operation *ask(pa_context *c, const struct operation_kind *kind, union operation_cb cb, void *userdata,
                         const char *name, uint32_t index) {
    pa_operation *o;
    if (c->state != PA_CONTEXT_READY) {
        context_fail(c, PA_ERR_BADSTATE);
        return NULL;
    }
    o = operation_new(c, NULL, kind, cb, userdata);
    if (o != NULL) {
        o->index = index, o->name = name != NULL ? strdup(name) : NULL;
    }
    return o;
}

pa_operation *pa_context_get_server_info(pa_context *c, pa_server_info_cb_t cb, void *userdata) {
    return ask(c, &server_kind, (union operation_cb){.server_info = cb}, userdata, NULL, 0);
}

pa_operation *pa_context_get_sink_info_by_name(pa_context *c, const char *name, pa_sink_info_cb_t cb, void *userdata) {
    return ask(c, &sinks_kind, (union operation_cb){.sink_info = cb}, userdata, name != NULL ? name : "", 0);
}

pa_operation *pa_context_get_sink_info_by_index(pa_context *c, uint32_t idx, pa_sink_info_cb_t cb, void *userdata) {
    return ask(c, &sinks_kind, (union operation_cb){.sink_info = cb}, userdata, NULL, idx);
}

pa_operation *pa_context_get_sink_info_list(pa_context *c, pa_sink_info_cb_t cb, void *userdata) {
    return ask(c, &sinks_kind, (union operation_cb){.sink_info = cb}, userdata, NULL, PA_INVALID_INDEX);
}

pa_operation *pa_context_get_source_info_by_name(pa_context *c, const char *name, pa_source_info_cb_t cb,
                                                 void *userdata) {
    return ask(c, &sources_kind, (union operation_cb){.source_info = cb}, userdata, name != NULL ? name : "", 0);
}

pa_operation *pa_context_get_source_info_by_index(pa_context *c, uint32_t idx, pa_source_info_cb_t cb, void *userdata) {
    return ask(c, &sources_kind, (union operation_cb){.source_info = cb}, userdata, "", idx);
}

pa_operation *pa_context_get_source_info_list(pa_context *c, pa_source_info_cb_t cb, void *userdata) {
    return ask(c, &sources_kind, (union operation_cb){.source_info = cb}, userdata, NULL, 0);
}

/* The context's ready playback stream with this index; NULL if none. */
static pa_stream *sink_input(pa_context *c, uint32_t idx) {
    for (pa_stream *s = c->streams; s != NULL; s = s->next) {
        if (s->index == idx && s->state == PA_STREAM_READY && s->direction == PA_STREAM_PLAYBACK) {
            return s;
        }
    }
    return NULL;
}

static void fill_sink_input(pa_sink_input_info *i, pa_stream *s) {
    memset(i, 0, sizeof *i);
    i->index = s->index, i->name = s->name, i->owner_module = PA_INVALID_INDEX, i->client = 0, i->sink = 0;
    i->sample_spec = s->spec, i->channel_map = s->map, i->volume = s->volume;
    i->buffer_usec = pa_bytes_to_usec((uint64_t)stream_unplayed_frames(s) * s->frame, &s->spec);
    i->sink_usec = device_usec(s->context), i->resample_method = "soundd", i->driver = "soundd";
    i->mute = s->muted, i->proplist = s->props, i->corked = s->corked, i->has_volume = 1, i->volume_writable = 1;
    i->format = s->format;
}

static void tell_one_input(pa_operation *o, pa_stream *s) {
    pa_sink_input_info i;
    fill_sink_input(&i, s);
    o->cb.sink_input_info(o->context, &i, 0, o->userdata);
}

static bool tell_inputs(pa_operation *o) {
    pa_stream *s = o->index == PA_INVALID_INDEX ? NULL : sink_input(o->context, o->index);
    if (o->cb.sink_input_info == NULL) {
        return true;
    }
    if (o->index != PA_INVALID_INDEX && s == NULL) {
        context_fail(o->context, PA_ERR_NOENTITY);
        o->cb.sink_input_info(o->context, NULL, -1, o->userdata);
        return true;
    }
    for (pa_stream *each = o->context->streams; s == NULL && each != NULL; each = each->next) {
        if (sink_input(o->context, each->index) == each) {
            tell_one_input(o, each);
        }
    }
    if (s != NULL) {
        tell_one_input(o, s);
    }
    o->cb.sink_input_info(o->context, NULL, 1, o->userdata);
    return true;
}

static const struct operation_kind inputs_kind = {.run = tell_inputs};

pa_operation *pa_context_get_sink_input_info(pa_context *c, uint32_t idx, pa_sink_input_info_cb_t cb, void *userdata) {
    if (idx == PA_INVALID_INDEX) {
        context_fail(c, PA_ERR_INVALID);
        return NULL;
    }
    return ask(c, &inputs_kind, (union operation_cb){.sink_input_info = cb}, userdata, NULL, idx);
}

pa_operation *pa_context_get_sink_input_info_list(pa_context *c, pa_sink_input_info_cb_t cb, void *userdata) {
    return ask(c, &inputs_kind, (union operation_cb){.sink_input_info = cb}, userdata, NULL, PA_INVALID_INDEX);
}

/* A volume or mute change made (s NULL: no such input), and reported. */
static bool finish_change(pa_operation *o, pa_stream *s) {
    if (s != NULL) {
        stream_apply_volume(s);
    } else {
        context_fail(o->context, PA_ERR_NOENTITY);
    }
    if (o->cb.context_success != NULL) {
        o->cb.context_success(o->context, s != NULL, o->userdata);
    }
    return true;
}

static bool change_volume(pa_operation *o) {
    pa_stream *s = sink_input(o->context, o->index);
    if (s != NULL) {
        s->volume = o->volume;
    }
    return finish_change(o, s);
}

static bool change_mute(pa_operation *o) {
    pa_stream *s = sink_input(o->context, o->index);
    if (s != NULL) {
        s->muted = o->flag;
    }
    return finish_change(o, s);
}

static const struct operation_kind volume_kind = {.run = change_volume};
static const struct operation_kind mute_kind = {.run = change_mute};

pa_operation *pa_context_set_sink_input_volume(pa_context *c, uint32_t idx, const pa_cvolume *volume,
                                               pa_context_success_cb_t cb, void *userdata) {
    pa_operation *o;
    if (!pa_cvolume_valid(volume)) {
        context_fail(c, PA_ERR_INVALID);
        return NULL;
    }
    o = ask(c, &volume_kind, (union operation_cb){.context_success = cb}, userdata, NULL, idx);
    if (o != NULL) {
        o->volume = *volume;
    }
    return o;
}

pa_operation *pa_context_set_sink_input_mute(pa_context *c, uint32_t idx, int mute, pa_context_success_cb_t cb,
                                             void *userdata) {
    pa_operation *o = ask(c, &mute_kind, (union operation_cb){.context_success = cb}, userdata, NULL, idx);
    if (o != NULL) {
        o->flag = mute != 0;
    }
    return o;
}

/* The move asked for is to the one sink there is: nothing to do but say whether both ends exist. */
static bool move_to_the_sink(pa_operation *o) {
    pa_stream *s = sink_input(o->context, o->index);
    return finish_change(o, o->name != NULL && names_the_sink(o) ? s : NULL);
}

static const struct operation_kind move_kind = {.run = move_to_the_sink};

pa_operation *pa_context_move_sink_input_by_name(pa_context *c, uint32_t idx, const char *sink_name,
                                                 pa_context_success_cb_t cb, void *userdata) {
    return ask(c, &move_kind, (union operation_cb){.context_success = cb}, userdata, sink_name != NULL ? sink_name : "",
               idx);
}

pa_operation *pa_context_move_sink_input_by_index(pa_context *c, uint32_t idx, uint32_t sink_idx,
                                                  pa_context_success_cb_t cb, void *userdata) {
    return pa_context_move_sink_input_by_name(c, idx, sink_idx == 0u ? RIO_SINK_NAME : "(no such sink)", cb, userdata);
}
