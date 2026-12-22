/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_CONTEXT_H
#define RIO_PULSE_CONTEXT_H

#include <stddef.h>
#include <stdint.h>

#include <pulse/def.h>
#include <pulse/mainloop-api.h>
#include <pulse/operation.h>
#include <pulse/proplist.h>
#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pa_context pa_context;
typedef void (*pa_context_notify_cb_t)(pa_context *c, void *userdata);
typedef void (*pa_context_success_cb_t)(pa_context *c, int success, void *userdata);
typedef void (*pa_context_event_cb_t)(pa_context *c, const char *name, pa_proplist *p, void *userdata);

pa_context *pa_context_new(pa_mainloop_api *mainloop, const char *name);
pa_context *pa_context_new_with_proplist(pa_mainloop_api *mainloop, const char *name, const pa_proplist *proplist);
pa_context *pa_context_ref(pa_context *c);
void pa_context_unref(pa_context *c);
void pa_context_set_state_callback(pa_context *c, pa_context_notify_cb_t cb, void *userdata);
void pa_context_set_event_callback(pa_context *c, pa_context_event_cb_t cb, void *userdata);
int pa_context_errno(const pa_context *c);
int pa_context_is_pending(const pa_context *c);
pa_context_state_t pa_context_get_state(const pa_context *c);
/* Connects to soundd (the server argument is ignored: there is one). */
int pa_context_connect(pa_context *c, const char *server, pa_context_flags_t flags, const pa_spawn_api *api);
void pa_context_disconnect(pa_context *c);
/* NULL: nothing is waiting to be sent, as here always. */
pa_operation *pa_context_drain(pa_context *c, pa_context_notify_cb_t cb, void *userdata);
pa_operation *pa_context_set_name(pa_context *c, const char *name, pa_context_success_cb_t cb, void *userdata);
const char *pa_context_get_server(const pa_context *c);
uint32_t pa_context_get_protocol_version(const pa_context *c);
uint32_t pa_context_get_server_protocol_version(const pa_context *c);
int pa_context_is_local(const pa_context *c);
uint32_t pa_context_get_index(const pa_context *c);
pa_time_event *pa_context_rttime_new(const pa_context *c, pa_usec_t usec, pa_time_event_cb_t cb, void *userdata);
void pa_context_rttime_restart(const pa_context *c, pa_time_event *e, pa_usec_t usec);
size_t pa_context_get_tile_size(const pa_context *c, const pa_sample_spec *ss);

#ifdef __cplusplus
}
#endif

#endif
