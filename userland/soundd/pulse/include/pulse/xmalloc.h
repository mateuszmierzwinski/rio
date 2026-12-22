/* RIO's libpulse (plan E3.4): see sample.h for what this is. */
#ifndef RIO_PULSE_XMALLOC_H
#define RIO_PULSE_XMALLOC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Allocation that aborts rather than return NULL. */
void *pa_xmalloc(size_t l);
void *pa_xmalloc0(size_t l);
void *pa_xrealloc(void *ptr, size_t size);
void pa_xfree(void *p);
char *pa_xstrdup(const char *s);
char *pa_xstrndup(const char *s, size_t l);
void *pa_xmemdup(const void *p, size_t l);

#ifdef __cplusplus
}
#endif

#endif
