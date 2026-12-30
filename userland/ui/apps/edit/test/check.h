/* The tests' one tool: a check that says where it failed and is counted. */
#ifndef RIO_EDIT_TEST_CHECK_H
#define RIO_EDIT_TEST_CHECK_H

#include <stdio.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

/* A test program's last line: what it found, as its exit. */
#define CHECKS_DONE() (failures == 0 ? 0 : (fprintf(stderr, "%d check(s) failed\n", failures), 1))

#endif
