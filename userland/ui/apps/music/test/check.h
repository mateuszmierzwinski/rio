/* What every test here counts its failures with. */
#ifndef RIO_MUSIC_TEST_CHECK_H
#define RIO_MUSIC_TEST_CHECK_H

#include <stdbool.h>
#include <stdio.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

#endif
