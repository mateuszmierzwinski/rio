/* check — the tests' one macro: a failed check says where, and the test
 * exits non-zero at the end. */
#ifndef SOUNDD_TEST_CHECK_H
#define SOUNDD_TEST_CHECK_H

#include <stdio.h>

static int check_failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            check_failures++;                                             \
        }                                                                 \
    } while (0)

#define RUN(test)                    \
    do {                             \
        fprintf(stderr, "%s\n", #test); \
        test();                      \
    } while (0)

#endif
