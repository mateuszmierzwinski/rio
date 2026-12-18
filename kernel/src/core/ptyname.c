#include "core/ptyname.h"

#include <stddef.h>

/* The part after "/dev/pts/", or NULL when the path does not start so. */
static const char *after_prefix(const char *path) {
    static const char prefix[] = "/dev/pts/";
    for (uint32_t i = 0; prefix[i] != '\0'; i++) {
        if (path[i] != prefix[i]) {
            return NULL;
        }
    }
    return path + sizeof prefix - 1u;
}

uint32_t ptyname_number(const char *path, uint32_t limit) {
    const char *digits = path != NULL ? after_prefix(path) : NULL;
    uint64_t n = 0; /* 64 bits: checked after every digit, so it never wraps */
    if (digits == NULL || digits[0] == '\0' || (digits[0] == '0' && digits[1] != '\0')) {
        return limit;
    }
    for (const char *c = digits; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') {
            return limit;
        }
        n = n * 10u + (uint64_t)(*c - '0');
        if (n >= limit) {
            return limit;
        }
    }
    return (uint32_t)n;
}
