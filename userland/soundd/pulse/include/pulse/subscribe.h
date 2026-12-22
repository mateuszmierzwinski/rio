/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_SUBSCRIBE_H
#define RIO_PULSE_SUBSCRIBE_H

#include <stdint.h>

#include <pulse/context.h>
#include <pulse/def.h>
#include <pulse/operation.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*pa_context_subscribe_cb_t)(pa_context *c, pa_subscription_event_type_t t, uint32_t idx,
                                          void *userdata);

/* Accepted; RIO's one sink never comes or goes, so no event is ever sent. */
pa_operation *pa_context_subscribe(pa_context *c, pa_subscription_mask_t m, pa_context_success_cb_t cb,
                                   void *userdata);
void pa_context_set_subscribe_callback(pa_context *c, pa_context_subscribe_cb_t cb, void *userdata);

#ifdef __cplusplus
}
#endif

#endif
