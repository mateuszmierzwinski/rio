/* RIO's libpulse (plan E3.4): error strings (see sample.h for what this is). */
#ifndef RIO_PULSE_ERROR_H
#define RIO_PULSE_ERROR_H

#ifdef __cplusplus
extern "C" {
#endif

/* A sentence for an error code; never NULL. */
const char *pa_strerror(int error);

#ifdef __cplusplus
}
#endif

#endif
