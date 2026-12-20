// SPDX-License-Identifier: MIT
//
// The shape every ladder test shares (T1..T7): open a headless context, run
// the test's body, write one JSON result line (harness.h gh_result_write) and
// exit 0 pass, 1 fail, 77 skipped (no loader or no device).
#ifndef RIO_TESTS_GPU_LADDER_H
#define RIO_TESTS_GPU_LADDER_H

#include "harness.h"

// gh_test_body runs a test on an open context. It fills checksum and detail
// (a static or caller-owned string) and returns 1 on pass, 0 on fail.
typedef int (*gh_test_body)(struct gh_vk *ctx, uint64_t *checksum, const char **detail);

// gh_ladder_main opens the context (RIO_VK_DEVICE picks the device), times
// body, writes the result and returns the process exit status.
int gh_ladder_main(const char *test, gh_test_body body);

// gh_ladder_set_ms replaces the reported time (by default the whole body's)
// with ms: T7 reports its blur, not its setup and checking.
void gh_ladder_set_ms(double ms);

// gh_ladder_stable_renders draws s runs times and compares every checksum with
// the first. Returns 1 when all agree, with the checksum; else 0 and detail.
int gh_ladder_stable_renders(struct gh_vk *ctx, struct gh_scene *s, int runs, uint64_t *checksum,
			     const char **detail);

// gh_ladder_save writes s's pixels (RGBA8) as <RIO_GPU_OUT>/<name>.ppm, when
// that variable names a directory.
void gh_ladder_save(const struct gh_scene *s, const char *name);

// GH_SUBMIT_TIMEOUT_MS bounds one GPU submission; beyond it the test reports a
// hang (VK_TIMEOUT) rather than waiting for ever.
#define GH_SUBMIT_TIMEOUT_MS 10000u

#endif
