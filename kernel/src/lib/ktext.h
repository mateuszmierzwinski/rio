/* ktext — the two string chores the kernel's tables share (named areas,
 * membership, ports): whether two names are the same, and a bounded copy.
 * Inline, as they are a loop each. */
#ifndef MINIKERN_LIB_KTEXT_H
#define MINIKERN_LIB_KTEXT_H

#include <stdbool.h>
#include <stddef.h>

static inline bool ktext_same(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

/* Copies from into to, cut to room - 1 bytes, always ended. */
static inline void ktext_copy(char *to, const char *from, size_t room) {
    size_t i = 0;
    for (; i + 1u < room && from[i] != '\0'; i++) {
        to[i] = from[i];
    }
    to[i] = '\0';
}

#endif
