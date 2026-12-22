/* RIO's libpulse (plan E3.4): definitions (see sample.h for what this is). */
#ifndef RIO_PULSE_DEF_H
#define RIO_PULSE_DEF_H

#include <stdint.h>
#include <sys/time.h>

#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PA_INVALID_INDEX ((uint32_t)-1)

typedef enum pa_context_state {
    PA_CONTEXT_UNCONNECTED = 0,
    PA_CONTEXT_CONNECTING = 1,
    PA_CONTEXT_AUTHORIZING = 2,
    PA_CONTEXT_SETTING_NAME = 3,
    PA_CONTEXT_READY = 4,
    PA_CONTEXT_FAILED = 5,
    PA_CONTEXT_TERMINATED = 6
} pa_context_state_t;

static inline int PA_CONTEXT_IS_GOOD(pa_context_state_t x) {
    return x == PA_CONTEXT_CONNECTING || x == PA_CONTEXT_AUTHORIZING || x == PA_CONTEXT_SETTING_NAME ||
           x == PA_CONTEXT_READY;
}

typedef enum pa_stream_state {
    PA_STREAM_UNCONNECTED = 0,
    PA_STREAM_CREATING = 1,
    PA_STREAM_READY = 2,
    PA_STREAM_FAILED = 3,
    PA_STREAM_TERMINATED = 4
} pa_stream_state_t;

static inline int PA_STREAM_IS_GOOD(pa_stream_state_t x) {
    return x == PA_STREAM_CREATING || x == PA_STREAM_READY;
}

typedef enum pa_operation_state {
    PA_OPERATION_RUNNING = 0,
    PA_OPERATION_DONE = 1,
    PA_OPERATION_CANCELLED = 2
} pa_operation_state_t;

typedef enum pa_context_flags {
    PA_CONTEXT_NOFLAGS = 0,
    PA_CONTEXT_NOAUTOSPAWN = 1,
    PA_CONTEXT_NOFAIL = 2
} pa_context_flags_t;

typedef enum pa_stream_flags {
    PA_STREAM_NOFLAGS = 0,
    PA_STREAM_START_CORKED = 1,
    PA_STREAM_INTERPOLATE_TIMING = 2,
    PA_STREAM_NOT_MONOTONIC = 4,
    PA_STREAM_AUTO_TIMING_UPDATE = 8,
    PA_STREAM_NO_REMAP_CHANNELS = 16,
    PA_STREAM_NO_REMIX_CHANNELS = 32,
    PA_STREAM_FIX_FORMAT = 64,
    PA_STREAM_FIX_RATE = 128,
    PA_STREAM_FIX_CHANNELS = 256,
    PA_STREAM_DONT_MOVE = 512,
    PA_STREAM_VARIABLE_RATE = 1024,
    PA_STREAM_PEAK_DETECT = 2048,
    PA_STREAM_START_MUTED = 4096,
    PA_STREAM_ADJUST_LATENCY = 8192,
    PA_STREAM_EARLY_REQUESTS = 16384,
    PA_STREAM_DONT_INHIBIT_AUTO_SUSPEND = 32768,
    PA_STREAM_START_UNMUTED = 65536,
    PA_STREAM_FAIL_ON_SUSPEND = 131072,
    PA_STREAM_RELATIVE_VOLUME = 262144,
    PA_STREAM_PASSTHROUGH = 524288
} pa_stream_flags_t;

typedef enum pa_seek_mode {
    PA_SEEK_RELATIVE = 0,
    PA_SEEK_ABSOLUTE = 1,
    PA_SEEK_RELATIVE_ON_READ = 2,
    PA_SEEK_RELATIVE_END = 3
} pa_seek_mode_t;

typedef enum pa_subscription_mask {
    PA_SUBSCRIPTION_MASK_NULL = 0,
    PA_SUBSCRIPTION_MASK_SINK = 1,
    PA_SUBSCRIPTION_MASK_SOURCE = 2,
    PA_SUBSCRIPTION_MASK_SINK_INPUT = 4,
    PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT = 8,
    PA_SUBSCRIPTION_MASK_MODULE = 16,
    PA_SUBSCRIPTION_MASK_CLIENT = 32,
    PA_SUBSCRIPTION_MASK_SAMPLE_CACHE = 64,
    PA_SUBSCRIPTION_MASK_SERVER = 128,
    PA_SUBSCRIPTION_MASK_CARD = 512,
    PA_SUBSCRIPTION_MASK_ALL = 767
} pa_subscription_mask_t;

typedef enum pa_subscription_event_type {
    PA_SUBSCRIPTION_EVENT_SINK = 0,
    PA_SUBSCRIPTION_EVENT_SOURCE = 1,
    PA_SUBSCRIPTION_EVENT_SINK_INPUT = 2,
    PA_SUBSCRIPTION_EVENT_SOURCE_OUTPUT = 3,
    PA_SUBSCRIPTION_EVENT_MODULE = 4,
    PA_SUBSCRIPTION_EVENT_CLIENT = 5,
    PA_SUBSCRIPTION_EVENT_SAMPLE_CACHE = 6,
    PA_SUBSCRIPTION_EVENT_SERVER = 7,
    PA_SUBSCRIPTION_EVENT_CARD = 9,
    PA_SUBSCRIPTION_EVENT_FACILITY_MASK = 15,
    PA_SUBSCRIPTION_EVENT_NEW = 0,
    PA_SUBSCRIPTION_EVENT_CHANGE = 16,
    PA_SUBSCRIPTION_EVENT_REMOVE = 32,
    PA_SUBSCRIPTION_EVENT_TYPE_MASK = 48
} pa_subscription_event_type_t;

typedef struct pa_timing_info {
    struct timeval timestamp;
    int synchronized_clocks;
    pa_usec_t sink_usec;
    pa_usec_t source_usec;
    pa_usec_t transport_usec;
    int playing;
    int write_index_corrupt;
    int64_t write_index;
    int read_index_corrupt;
    int64_t read_index;
    pa_usec_t configured_sink_usec;
    pa_usec_t configured_source_usec;
    int64_t since_underrun;
} pa_timing_info;

/* Spawning a server: RIO never spawns one, the structure is passed and ignored. */
typedef struct pa_spawn_api {
    void (*prefork)(void);
    void (*postfork)(void);
    void (*atfork)(void);
} pa_spawn_api;

typedef enum pa_sink_flags {
    PA_SINK_NOFLAGS = 0,
    PA_SINK_HW_VOLUME_CTRL = 1,
    PA_SINK_LATENCY = 2,
    PA_SINK_HARDWARE = 4,
    PA_SINK_NETWORK = 8,
    PA_SINK_HW_MUTE_CTRL = 16,
    PA_SINK_DECIBEL_VOLUME = 32,
    PA_SINK_FLAT_VOLUME = 64,
    PA_SINK_DYNAMIC_LATENCY = 128,
    PA_SINK_SET_FORMATS = 256
} pa_sink_flags_t;

typedef enum pa_sink_state {
    PA_SINK_INVALID_STATE = -1,
    PA_SINK_RUNNING = 0,
    PA_SINK_IDLE = 1,
    PA_SINK_SUSPENDED = 2
} pa_sink_state_t;

typedef enum pa_source_flags {
    PA_SOURCE_NOFLAGS = 0
} pa_source_flags_t;

typedef enum pa_source_state {
    PA_SOURCE_INVALID_STATE = -1,
    PA_SOURCE_RUNNING = 0,
    PA_SOURCE_IDLE = 1,
    PA_SOURCE_SUSPENDED = 2
} pa_source_state_t;

typedef enum pa_port_available {
    PA_PORT_AVAILABLE_UNKNOWN = 0,
    PA_PORT_AVAILABLE_NO = 1,
    PA_PORT_AVAILABLE_YES = 2
} pa_port_available_t;

typedef enum pa_stream_direction {
    PA_STREAM_NODIRECTION = 0,
    PA_STREAM_PLAYBACK = 1,
    PA_STREAM_RECORD = 2,
    PA_STREAM_UPLOAD = 3
} pa_stream_direction_t;

typedef struct pa_buffer_attr {
    uint32_t maxlength, tlength, prebuf, minreq, fragsize;
} pa_buffer_attr;

typedef enum pa_error_code {
    PA_OK = 0,
    PA_ERR_ACCESS = 1,
    PA_ERR_COMMAND = 2,
    PA_ERR_INVALID = 3,
    PA_ERR_EXIST = 4,
    PA_ERR_NOENTITY = 5,
    PA_ERR_CONNECTIONREFUSED = 6,
    PA_ERR_PROTOCOL = 7,
    PA_ERR_TIMEOUT = 8,
    PA_ERR_AUTHKEY = 9,
    PA_ERR_INTERNAL = 10,
    PA_ERR_CONNECTIONTERMINATED = 11,
    PA_ERR_KILLED = 12,
    PA_ERR_INVALIDSERVER = 13,
    PA_ERR_MODINITFAILED = 14,
    PA_ERR_BADSTATE = 15,
    PA_ERR_NODATA = 16,
    PA_ERR_VERSION = 17,
    PA_ERR_TOOLARGE = 18,
    PA_ERR_NOTSUPPORTED = 19,
    PA_ERR_UNKNOWN = 20,
    PA_ERR_NOEXTENSION = 21,
    PA_ERR_OBSOLETE = 22,
    PA_ERR_NOTIMPLEMENTED = 23,
    PA_ERR_FORKED = 24,
    PA_ERR_IO = 25,
    PA_ERR_BUSY = 26,
    PA_ERR_MAX = 27
} pa_error_code_t;

#ifdef __cplusplus
}
#endif

#endif
