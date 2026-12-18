/* utsname — see utsname.h. */
#include "core/utsname.h"

#include <stddef.h>

#include "core/errno.h"

static char host[UTS_NAME_MAX + 1u] = "quokka";
static const char *release = "0.0.0";

const char *utsname_release(void) {
    return release;
}

void utsname_set_release(const char *r) {
    if (r != NULL) {
        release = r;
    }
}

const char *utsname_host(void) {
    return host;
}

int utsname_set_host(const char *name, uint32_t len) {
    if (len > UTS_NAME_MAX || (len > 0u && name == NULL)) {
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < len; i++) {
        if (name[i] == '\0') {
            return KERR_INVAL;
        }
    }
    for (uint32_t i = 0; i < len; i++) {
        host[i] = name[i];
    }
    host[len] = '\0';
    return KERR_OK;
}
