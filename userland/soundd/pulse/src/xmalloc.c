/* xmalloc — allocation that aborts rather than fail (plan E3.4), as the API
 * promises its callers. */
#include <stdlib.h>
#include <string.h>

#include <pulse/version.h>
#include <pulse/xmalloc.h>

static void *checked(void *p) {
    if (p == NULL) {
        abort();
    }
    return p;
}

void *pa_xmalloc(size_t l) { return checked(malloc(l != 0 ? l : 1u)); }

void *pa_xmalloc0(size_t l) { return checked(calloc(1, l != 0 ? l : 1u)); }

void *pa_xrealloc(void *ptr, size_t size) { return checked(realloc(ptr, size != 0 ? size : 1u)); }

void pa_xfree(void *p) { free(p); }

char *pa_xstrdup(const char *s) { return s == NULL ? NULL : checked(strdup(s)); }

char *pa_xstrndup(const char *s, size_t l) { return s == NULL ? NULL : checked(strndup(s, l)); }

void *pa_xmemdup(const void *p, size_t l) { return p == NULL ? NULL : memcpy(pa_xmalloc(l), p, l); }

const char *pa_get_library_version(void) { return pa_get_headers_version(); }
