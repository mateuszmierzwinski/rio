/* bytes — copying and filling memory, a word at a time.
 *
 * The C library's three, by their own names: the kernel has its own
 * (lib/kmem.c), a host test has libc's. Core code calls these instead of a
 * loop over bytes of its own: under `-fno-builtin` such a loop stays a loop
 * over bytes, and a cache page or a log record copied that way costs eight
 * times what it has to. */
#ifndef MINIKERN_CORE_BYTES_H
#define MINIKERN_CORE_BYTES_H

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n); /* the two may overlap */
void *memset(void *dst, int c, size_t n);

#endif
