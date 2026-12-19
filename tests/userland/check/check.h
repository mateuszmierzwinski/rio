// SPDX-License-Identifier: MIT
//
// The reporting the userland contract tests share (plan B2). One line per
// check, "name ok|FAIL detail", and a last line with the verdict; main
// returns check_result(), so the exit status says it too. The same static
// binary runs on Linux, the reference, and on minikern.
#ifndef RIO_TESTS_USERLAND_CHECK_H
#define RIO_TESTS_USERLAND_CHECK_H

#include <errno.h>
#include <stdio.h>

static int check_failures;

static inline void check_start(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
}

/* check_that reports a condition, with a number that helps when it fails. */
static inline void check_that(const char *name, int ok, long detail)
{
	printf("%s %s %ld\n", name, ok ? "ok" : "FAIL", detail);
	check_failures += !ok;
}

/* check_text is the same with words for the detail. */
static inline void check_text(const char *name, int ok, const char *detail)
{
	printf("%s %s %s\n", name, ok ? "ok" : "FAIL", detail);
	check_failures += !ok;
}

/* check_rc reports a call's result against the one wanted: pass the return
 * value, -1 standing for errno; want is a value or a negative errno. */
static inline void check_rc(const char *name, long rc, long want)
{
	long have = rc == -1 ? -errno : rc;
	check_that(name, have == want, have);
}

static inline int check_result(const char *suite)
{
	printf("%s: %s\n", suite, check_failures == 0 ? "all ok" : "FAILED");
	return check_failures == 0 ? 0 : 1;
}

#endif
