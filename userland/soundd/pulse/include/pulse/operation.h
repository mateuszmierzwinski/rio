/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_OPERATION_H
#define RIO_PULSE_OPERATION_H

#include <pulse/def.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pa_operation pa_operation;
typedef void (*pa_operation_notify_cb_t)(pa_operation *o, void *userdata);

pa_operation *pa_operation_ref(pa_operation *o);
void pa_operation_unref(pa_operation *o);
void pa_operation_cancel(pa_operation *o);
pa_operation_state_t pa_operation_get_state(const pa_operation *o);
void pa_operation_set_state_callback(pa_operation *o, pa_operation_notify_cb_t cb, void *userdata);

#ifdef __cplusplus
}
#endif

#endif
