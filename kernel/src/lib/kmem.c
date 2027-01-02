/* The four functions a C compiler may emit calls to even in freestanding code
 * (struct copies and initialisers). Kernel-only: a host build has libc's. */
#include <stddef.h>

/* A word of the machine that may alias anything: what a copy moves at a time.
 * A byte at a time (as these were until 2026-12-25) is eight stores where one
 * will do, and every structure copy, cache page and log record went through
 * it. Only whole, aligned words: the U74 has no unaligned access of its own
 * (the firmware emulates it, hundreds of times slower). */
typedef unsigned long __attribute__((may_alias)) word_t;
#define WORD sizeof(word_t)

void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;
    word_t fill = (word_t)(unsigned char)c * (word_t)0x0101010101010101ul;
    for (; n > 0 && ((unsigned long)d & (WORD - 1u)) != 0; n--) {
        *d++ = (unsigned char)c;
    }
    for (; n >= WORD; n -= WORD, d += WORD) {
        *(word_t *)(void *)d = fill;
    }
    while (n-- > 0) {
        *d++ = (unsigned char)c;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    if ((((unsigned long)d ^ (unsigned long)s) & (WORD - 1u)) == 0) {
        for (; n > 0 && ((unsigned long)d & (WORD - 1u)) != 0; n--) {
            *d++ = *s++;
        }
        for (; n >= 4u * WORD; n -= 4u * WORD, d += 4u * WORD, s += 4u * WORD) { /* the loads first: none waits for a store */
            const word_t *in = (const word_t *)(const void *)s;
            word_t *out = (word_t *)(void *)d;
            word_t a = in[0], b = in[1], c = in[2], e = in[3];
            out[0] = a, out[1] = b, out[2] = c, out[3] = e;
        }
        for (; n >= WORD; n -= WORD, d += WORD, s += WORD) {
            *(word_t *)(void *)d = *(const word_t *)(const void *)s;
        }
    }
    while (n-- > 0) {
        *d++ = *s++;
    }
    return dst;
}

/* Forwards wherever that is safe, which is also when the two do not overlap at all: only a destination that
 * begins inside the source is copied from its end. (Until 2027-01-01 every copy to a higher address went a
 * byte at a time, overlapping or not: a log record's blocks among them.) */
void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d <= s || d >= s + n) {
        return memcpy(dst, src, n);
    }
    d += n, s += n;
    if ((((unsigned long)d ^ (unsigned long)s) & (WORD - 1u)) == 0) {
        for (; n > 0 && ((unsigned long)d & (WORD - 1u)) != 0; n--) {
            *--d = *--s;
        }
        for (; n >= WORD; n -= WORD) {
            d -= WORD, s -= WORD;
            *(word_t *)(void *)d = *(const word_t *)(const void *)s;
        }
    }
    while (n-- > 0) {
        *--d = *--s;
    }
    return dst;
}

/* Whole words while they are the same, when both can be read as words; the bytes of the first that differs. */
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a;
    const unsigned char *y = b;
    if ((((unsigned long)x ^ (unsigned long)y) & (WORD - 1u)) == 0) {
        for (; n > 0 && ((unsigned long)x & (WORD - 1u)) != 0; n--, x++, y++) {
            if (*x != *y) {
                return *x - *y;
            }
        }
        for (; n >= WORD && *(const word_t *)(const void *)x == *(const word_t *)(const void *)y; n -= WORD) {
            x += WORD, y += WORD;
        }
    }
    for (; n > 0; n--, x++, y++) {
        if (*x != *y) {
            return *x - *y;
        }
    }
    return 0;
}
