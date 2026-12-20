// SPDX-License-Identifier: MIT
//
// gh_ladder_main: the common frame of the ladder tests (ladder.h).
#include <stdio.h>
#include <stdlib.h>

#include "ladder.h"

// reported_ms is a time a test set with gh_ladder_set_ms; < 0 = none.
static double reported_ms = -1.0;

void gh_ladder_set_ms(double ms)
{
	reported_ms = ms;
}

int gh_ladder_stable_renders(struct gh_vk *ctx, struct gh_scene *s, int runs, uint64_t *checksum,
			     const char **detail)
{
	for (int i = 0; i < runs; i++) {
		VkResult r = gh_scene_render(ctx, s, GH_SUBMIT_TIMEOUT_MS);
		uint64_t sum;

		if (r != VK_SUCCESS) {
			*detail = gh_vk_result_name(r);
			return 0;
		}
		sum = gh_image_checksum(s->image.width, s->image.height, 4u, s->image.width * 4u, s->readback.map);
		if (i > 0 && sum != *checksum) {
			*detail = "checksum differs between renders";
			return 0;
		}
		*checksum = sum;
	}
	return 1;
}

void gh_ladder_save(const struct gh_scene *s, const char *name)
{
	const char *dir = getenv("RIO_GPU_OUT");
	char path[4096];

	if (dir && *dir && snprintf(path, sizeof path, "%s/%s.ppm", dir, name) < (int)sizeof path)
		gh_ppm_save(path, s->image.width, s->image.height, s->image.width * 4u, s->readback.map);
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
