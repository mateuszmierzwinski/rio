/* internal — the objects behind RIO's libpulse (plan E3.4). Every one of them
 * is touched only with its loop's lock held (the threaded mainloop's), or from
 * the one thread that runs a plain mainloop: PulseAudio's own contract, which
 * programs already keep. */
#ifndef RIO_PULSE_INTERNAL_H
#define RIO_PULSE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pulse/pulseaudio.h>

#include "stream_client.h"

#define RIO_SINK_NAME "rio.jack"
#define RIO_SOURCE_NAME "rio.nosource"
#define RIO_SERVICE_USEC 5000u   /* a stream looked after every 5 ms */
#define RIO_IDLE_USEC 100000u    /* a context with no stream, every 100 ms */
#define RIO_TIMING_USEC 100000u  /* automatic timing updates, every 100 ms */
#define RIO_TIMEVAL_RTCLOCK (1U << 30) /* a timeval's usec bit: monotonic time */

/* ---- events and loops (loop.c) ---- */

enum loop_kind { LOOP_IO, LOOP_TIME, LOOP_DEFER };

struct loop;

/* One event of any kind; pa_io_event, pa_time_event and pa_defer_event each
 * hold one first, so a pointer to either is a pointer to this. */
struct loop_event {
    struct loop *loop;
    struct loop_event *next;
    enum loop_kind kind;
    bool dead, enabled;
    int fd;
    pa_io_event_flags_t events;
    pa_usec_t deadline; /* monotonic */
    struct timeval tv;  /* as the program gave it, given back to its callback */
    union {
        pa_io_event_cb_t io;
        pa_time_event_cb_t time;
        pa_defer_event_cb_t defer;
    } cb;
    union {
        pa_io_event_destroy_cb_t io;
        pa_time_event_destroy_cb_t time;
        pa_defer_event_destroy_cb_t defer;
    } destroy;
    void *userdata;
};

struct pa_io_event { struct loop_event ev; };
struct pa_time_event { struct loop_event ev; };
struct pa_defer_event { struct loop_event ev; };

/* Called around the wait for events: the threaded loop lets its lock go there. */
struct loop_lock {
    void (*release)(void *owner);
    void (*acquire)(void *owner);
    void *owner;
};

struct loop {
    pa_mainloop_api api; /* first: the api's pointer is the loop's */
    struct loop_event *events;
    int wake[2];
    bool quit, swept;
    int retval;
    struct loop_lock lock;
};

int loop_init(struct loop *l, void *owner_api_userdata);
void loop_destroy(struct loop *l);
/* One pass: due events dispatched; waits at most `block` allows. The number
 * dispatched, or -1 once quit. */
int loop_iterate(struct loop *l, bool block);
void loop_wakeup(struct loop *l);
struct loop *loop_of(pa_mainloop_api *api);

/* ---- operations (operation.c) ---- */

struct pa_operation;

/* Whichever callback an operation was given, by what it reports. */
union operation_cb {
    pa_stream_success_cb_t stream_success;
    pa_context_success_cb_t context_success;
    pa_context_notify_cb_t context_notify;
    pa_server_info_cb_t server_info;
    pa_sink_info_cb_t sink_info;
    pa_source_info_cb_t source_info;
    pa_sink_input_info_cb_t sink_input_info;
};

/* What an operation does when the loop gets to it: true when it is finished
 * (its callback called), false to be asked again (a drain). */
struct operation_kind {
    bool (*run)(struct pa_operation *o);
};

struct pa_operation {
    int refs;
    pa_operation_state_t state;
    pa_context *context;
    pa_stream *stream; /* a stream's operation: referenced */
    const struct operation_kind *kind;
    union operation_cb cb;
    void *userdata;
    pa_operation_notify_cb_t state_cb;
    void *state_userdata;
    struct pa_operation *next;
    uint32_t index;   /* the sink input it is about */
    pa_cvolume volume;
    pa_buffer_attr attr; /* set_buffer_attr's */
    uint32_t rate;       /* update_sample_rate's */
    int flag;            /* cork's on/off, mute's */
    char *name;       /* the sink name asked for */
};

/* A queued operation, referenced by the context until it finishes; the
 * returned reference is the caller's. NULL with the context's error set. */
pa_operation *operation_new(pa_context *c, pa_stream *s, const struct operation_kind *kind, union operation_cb cb,
                            void *userdata);
void operation_finish(pa_operation *o);
void operation_cancel_for(pa_context *c, const pa_stream *s);
void operation_run_pending(pa_context *c);

/* ---- contexts (context.c) ---- */

/* A callback a program set, and its userdata. */
struct callback {
    union {
        pa_context_notify_cb_t context_notify;
        pa_context_subscribe_cb_t subscribe;
        pa_context_event_cb_t context_event;
        pa_stream_notify_cb_t notify;
        pa_stream_request_cb_t request;
        pa_stream_event_cb_t event;
    } fn;
    void *userdata;
};

struct pa_context {
    int refs;
    pa_mainloop_api *api;
    pa_context_state_t state;
    int error;
    char *name;
    pa_proplist *props;
    struct callback state_cb, subscribe_cb, event_cb;
    pa_stream *streams;
    pa_operation *pending;
    pa_time_event *service;
    pa_defer_event *dispatch;
    uint32_t next_index;
    uint32_t device_rate, period_frames;
};

int context_fail(pa_context *c, int error);
void context_set_state(pa_context *c, pa_context_state_t st);
void context_kick(pa_context *c);
/* The streams device ("/dev/area/core.servers.audio.playback"); the tests point it at a file. */
const char *rio_pulse_device(void);
void rio_pulse_use_device(const char *path);

/* An errno from opening soundd's area or a slot, as PulseAudio's code. */
int pulse_error_of_errno(int e);

/* ---- streams (stream*.c) ---- */

struct pa_stream {
    int refs;
    pa_context *context;
    pa_stream *next;
    char *name;
    pa_proplist *props;
    pa_sample_spec spec;
    pa_channel_map map;
    pa_format_info *format;
    pa_stream_state_t state;
    pa_stream_direction_t direction;
    pa_stream_flags_t flags;
    uint32_t index;
    pa_buffer_attr attr;
    pa_timing_info timing;
    struct stream_client client;
    bool open, corked, had_data, underflowed, started;
    uint32_t out_channels;
    size_t frame;
    int16_t *pending; /* converted frames the ring had no room for yet */
    uint32_t pending_frames, pending_cap;
    void *write_buffer; /* begin_write's */
    size_t write_buffer_size;
    int64_t written_bytes, since_underrun;
    uint64_t frames_written;
    pa_cvolume volume;
    int muted;
    pa_usec_t last_timing, last_time;
    struct callback state_cb, write_cb, read_cb, underflow_cb, overflow_cb, started_cb, latency_cb, moved_cb,
        suspended_cb, event_cb, buffer_attr_cb;
};

void stream_set_state(pa_stream *s, pa_stream_state_t st);
void stream_service(pa_stream *s);
void stream_refresh_timing(pa_stream *s);
uint32_t stream_unplayed_frames(const pa_stream *s);
void stream_push_pending(pa_stream *s);
void stream_apply_volume(pa_stream *s);
void stream_fill_buffer_attr(pa_stream *s, const pa_buffer_attr *asked);
void stream_close_client(pa_stream *s);
void notify(const struct callback *cb, pa_stream *s);

#endif
