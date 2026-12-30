/* A test's checks: a failed one says where and is counted; the test's main returns the count. */
#ifndef RIO_GAMES_TEST_CHECK_H
#define RIO_GAMES_TEST_CHECK_H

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
