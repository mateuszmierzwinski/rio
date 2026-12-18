// SPDX-License-Identifier: MIT
//
// gh_ladder_main: the common frame of the ladder tests (ladder.h).
#include <stdio.h>

#include "ladder.h"

// reported_ms is a time a test set with gh_ladder_set_ms; < 0 = none.
static double reported_ms = -1.0;

void gh_ladder_set_ms(double ms)
{
	reported_ms = ms;
}

// skipped writes the result of a test that had nothing to run on.
static int skipped(const char *test)
{
	struct gh_result r = {.test = test, .skipped = 1, .device = "", .detail = "no Vulkan loader or device"};

	gh_result_write(stdout, &r);
	return 77;
}

int gh_ladder_main(const char *test, gh_test_body body)
{
	struct gh_vk ctx;
	struct gh_vk_options opts = {.application = test};
	struct gh_result r = {.test = test, .detail = ""};
	VkResult open;
	double start;

	gh_vk_options_from_env(&opts);
	open = gh_vk_open(&ctx, &opts, stderr);
	if (open == VK_ERROR_INITIALIZATION_FAILED || open == VK_ERROR_INCOMPATIBLE_DRIVER)
		return skipped(test);
	if (open != VK_SUCCESS) {
		r.detail = gh_vk_result_name(open);
		r.device = "";
		gh_result_write(stdout, &r);
		return 1;
	}
	r.device = ctx.properties.deviceName;
	start = gh_now_ms();
	r.pass = body(&ctx, &r.checksum, &r.detail);
	r.ms = reported_ms >= 0.0 ? reported_ms : gh_elapsed_ms(start);
	gh_result_write(stdout, &r);
	gh_vk_close(&ctx);
	return r.pass ? 0 : 1;
}
