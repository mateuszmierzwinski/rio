/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_RTCLOCK_H
#define RIO_PULSE_RTCLOCK_H

#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The monotonic clock, in microseconds. */
pa_usec_t pa_rtclock_now(void);

#ifdef __cplusplus
}
#endif

#endif
