/* proctext — text generated into a bounded buffer, for the /proc files. */
#ifndef MINIKERN_KERNEL_PROCTEXT_H
#define MINIKERN_KERNEL_PROCTEXT_H

#include <stdint.h>

/* Text being generated into out. Unlike adding up `kfmt_snprintf`'s
 * results, it never runs past `room`: that returns the length the output
 * *would* have had. `at` is what was written, which is what a /proc
 * generator returns. */
struct text {
    char *out;
    uint32_t room;
    uint32_t at;
};

/* Appends formatted text, as much as fits (the last byte is kept for a
 * terminator). */
void put(struct text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#endif
