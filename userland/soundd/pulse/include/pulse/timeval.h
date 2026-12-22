/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_TIMEVAL_H
#define RIO_PULSE_TIMEVAL_H

#include <sys/time.h>

#include <pulse/sample.h>

#ifdef __cplusplus
extern "C" {
#endif

struct timeval *pa_gettimeofday(struct timeval *tv);
pa_usec_t pa_timeval_diff(const struct timeval *a, const struct timeval *b);
int pa_timeval_cmp(const struct timeval *a, const struct timeval *b);
pa_usec_t pa_timeval_age(const struct timeval *tv);
struct timeval *pa_timeval_add(struct timeval *tv, pa_usec_t v);
struct timeval *pa_timeval_sub(struct timeval *tv, pa_usec_t v);
struct timeval *pa_timeval_store(struct timeval *tv, pa_usec_t v);
pa_usec_t pa_timeval_load(const struct timeval *tv);

#ifdef __cplusplus
}
#endif

#endif
