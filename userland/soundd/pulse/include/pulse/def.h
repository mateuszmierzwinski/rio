/* RIO's libpulse (plan E3.4): definitions (see sample.h for what this is). */
#ifndef RIO_PULSE_DEF_H
#define RIO_PULSE_DEF_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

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
