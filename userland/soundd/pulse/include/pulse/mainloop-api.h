/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_MAINLOOP_API_H
#define RIO_PULSE_MAINLOOP_API_H

#include <sys/time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pa_mainloop_api pa_mainloop_api;

typedef enum pa_io_event_flags {
    PA_IO_EVENT_NULL = 0,
    PA_IO_EVENT_INPUT = 1,
    PA_IO_EVENT_OUTPUT = 2,
    PA_IO_EVENT_HANGUP = 4,
    PA_IO_EVENT_ERROR = 8
} pa_io_event_flags_t;

typedef struct pa_io_event pa_io_event;
typedef void (*pa_io_event_cb_t)(pa_mainloop_api *ea, pa_io_event *e, int fd, pa_io_event_flags_t events,
                                 void *userdata);
typedef void (*pa_io_event_destroy_cb_t)(pa_mainloop_api *a, pa_io_event *e, void *userdata);
typedef struct pa_time_event pa_time_event;
typedef void (*pa_time_event_cb_t)(pa_mainloop_api *a, pa_time_event *e, const struct timeval *tv, void *userdata);
typedef void (*pa_time_event_destroy_cb_t)(pa_mainloop_api *a, pa_time_event *e, void *userdata);
typedef struct pa_defer_event pa_defer_event;
typedef void (*pa_defer_event_cb_t)(pa_mainloop_api *a, pa_defer_event *e, void *userdata);
typedef void (*pa_defer_event_destroy_cb_t)(pa_mainloop_api *a, pa_defer_event *e, void *userdata);

/* The event loop's table of operations; programs call through it, so its
 * layout is the ABI's. */
struct pa_mainloop_api {
    void *userdata;
    pa_io_event *(*io_new)(pa_mainloop_api *a, int fd, pa_io_event_flags_t events, pa_io_event_cb_t cb,
                           void *userdata);
    void (*io_enable)(pa_io_event *e, pa_io_event_flags_t events);
    void (*io_free)(pa_io_event *e);
    void (*io_set_destroy)(pa_io_event *e, pa_io_event_destroy_cb_t cb);
    pa_time_event *(*time_new)(pa_mainloop_api *a, const struct timeval *tv, pa_time_event_cb_t cb, void *userdata);
    void (*time_restart)(pa_time_event *e, const struct timeval *tv);
    void (*time_free)(pa_time_event *e);
    void (*time_set_destroy)(pa_time_event *e, pa_time_event_destroy_cb_t cb);
    pa_defer_event *(*defer_new)(pa_mainloop_api *a, pa_defer_event_cb_t cb, void *userdata);
    void (*defer_enable)(pa_defer_event *e, int b);
    void (*defer_free)(pa_defer_event *e);
    void (*defer_set_destroy)(pa_defer_event *e, pa_defer_event_destroy_cb_t cb);
    void (*quit)(pa_mainloop_api *a, int retval);
};

/* Runs callback once, from the loop, soon. */
void pa_mainloop_api_once(pa_mainloop_api *m, void (*callback)(pa_mainloop_api *m, void *userdata), void *userdata);

#ifdef __cplusplus
}
#endif

#endif
