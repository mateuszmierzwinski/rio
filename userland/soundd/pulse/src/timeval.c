/* timeval — clocks and timeval arithmetic (plan E3.4). */
#include <time.h>

#include <pulse/rtclock.h>
#include <pulse/timeval.h>

pa_usec_t pa_rtclock_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (pa_usec_t)t.tv_sec * PA_USEC_PER_SEC + (pa_usec_t)t.tv_nsec / 1000u;
}

struct timeval *pa_gettimeofday(struct timeval *tv) {
    gettimeofday(tv, NULL);
    return tv;
}

pa_usec_t pa_timeval_load(const struct timeval *tv) {
    return tv == NULL ? PA_USEC_INVALID : (pa_usec_t)tv->tv_sec * PA_USEC_PER_SEC + (pa_usec_t)tv->tv_usec;
}

struct timeval *pa_timeval_store(struct timeval *tv, pa_usec_t v) {
    tv->tv_sec = (time_t)(v / PA_USEC_PER_SEC);
    tv->tv_usec = (suseconds_t)(v % PA_USEC_PER_SEC);
    return tv;
}

pa_usec_t pa_timeval_diff(const struct timeval *a, const struct timeval *b) {
    pa_usec_t x = pa_timeval_load(a), y = pa_timeval_load(b);
    return x > y ? x - y : y - x;
}

int pa_timeval_cmp(const struct timeval *a, const struct timeval *b) {
    pa_usec_t x = pa_timeval_load(a), y = pa_timeval_load(b);
    return x < y ? -1 : x > y ? 1 : 0;
}

pa_usec_t pa_timeval_age(const struct timeval *tv) {
    struct timeval now;
    return pa_timeval_diff(pa_gettimeofday(&now), tv);
}

struct timeval *pa_timeval_add(struct timeval *tv, pa_usec_t v) {
    return pa_timeval_store(tv, pa_timeval_load(tv) + v);
}

struct timeval *pa_timeval_sub(struct timeval *tv, pa_usec_t v) {
    pa_usec_t t = pa_timeval_load(tv);
    return pa_timeval_store(tv, t > v ? t - v : 0u);
}
