/* check — what rio-vlc's tests count failures with. */
#ifndef RIO_VLC_TEST_CHECK_H
#define RIO_VLC_TEST_CHECK_H

#include <stdio.h>

static int failures;

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            failures++;                                                       \
        }                                                                     \
    } while (0)

#endif
