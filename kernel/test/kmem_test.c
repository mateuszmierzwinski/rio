/* The kernel's memset, memcpy, memmove and memcmp (lib/kmem.c), under other
 * names so that the host's own stay what the test compares with: every
 * length up to a few words at every alignment of both ends, bytes around
 * the range left alone, and moves that overlap either way. */
#include <stddef.h>

void *kmem_set(void *dst, int c, size_t n);
void *kmem_cpy(void *dst, const void *src, size_t n);
void *kmem_move(void *dst, const void *src, size_t n);
int kmem_cmp(const void *a, const void *b, size_t n);

#define memset kmem_set
#define memcpy kmem_cpy
#define memmove kmem_move
#define memcmp kmem_cmp
#include "lib/kmem.c"
#undef memset
#undef memcpy
#undef memmove
#undef memcmp

#include "ktest.h"

#define ROOM 96u
#define LONGEST 40u

static void fill(unsigned char *at, unsigned char first) {
    for (unsigned i = 0; i < ROOM; i++) {
        at[i] = (unsigned char)(first + i * 7u);
    }
}

static void test_set_fills_its_range_and_nothing_else(void) {
    unsigned char got[ROOM], want[ROOM];
    for (unsigned at = 0; at < 9u; at++) {
        for (unsigned n = 0; n <= LONGEST; n++) {
            fill(got, 1);
            fill(want, 1);
            KTEST_CHECK(kmem_set(got + 8u + at, 0xa5, n) == got + 8u + at);
            memset(want + 8u + at, 0xa5, n);
            KTEST_CHECK(memcmp(got, want, ROOM) == 0);
        }
    }
}

static void test_copy_at_every_alignment_of_both_ends(void) {
    unsigned char from[ROOM], got[ROOM], want[ROOM];
    fill(from, 3);
    for (unsigned d = 0; d < 9u; d++) {
        for (unsigned s = 0; s < 9u; s++) {
            for (unsigned n = 0; n <= LONGEST; n++) {
                fill(got, 100);
                fill(want, 100);
                KTEST_CHECK(kmem_cpy(got + 8u + d, from + s, n) == got + 8u + d);
                memcpy(want + 8u + d, from + s, n);
                KTEST_CHECK(memcmp(got, want, ROOM) == 0);
            }
        }
    }
}

static void test_move_overlapping_either_way(void) {
    unsigned char got[ROOM], want[ROOM];
    for (unsigned d = 0; d < 24u; d++) {
        for (unsigned s = 0; s < 24u; s++) {
            for (unsigned n = 0; n <= LONGEST; n++) {
                fill(got, 9);
                fill(want, 9);
                KTEST_CHECK(kmem_move(got + 16u + d, got + 16u + s, n) == got + 16u + d);
                memmove(want + 16u + d, want + 16u + s, n);
                KTEST_CHECK(memcmp(got, want, ROOM) == 0);
            }
        }
    }
}

static void test_compare(void) {
    KTEST_CHECK(kmem_cmp("abcd", "abcd", 4) == 0 && kmem_cmp("abcd", "abce", 3) == 0);
    KTEST_CHECK(kmem_cmp("abcd", "abce", 4) < 0 && kmem_cmp("abce", "abcd", 4) > 0 && kmem_cmp("x", "y", 0) == 0);
}

int main(void) {
    KTEST_RUN(test_set_fills_its_range_and_nothing_else);
    KTEST_RUN(test_copy_at_every_alignment_of_both_ends);
    KTEST_RUN(test_move_overlapping_either_way);
    KTEST_RUN(test_compare);
    return ktest_failures();
}
