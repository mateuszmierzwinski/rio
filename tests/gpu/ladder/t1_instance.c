// SPDX-License-Identifier: MIT
//
// T1 (plan A7.3, D2.1): create and destroy a Vulkan instance and device.
// Ten full open/close cycles on top of the frame's own, so a leak, a refused
// second instance or a teardown that does not let go shows up here first.
#include "ladder.h"

// T1_CYCLES is how many extra create/destroy cycles are run.
#define T1_CYCLES 10

// cycles opens and closes a fresh context T1_CYCLES times.
static int cycles(struct gh_vk *frame, uint64_t *checksum, const char **detail)
{
	struct gh_vk_options opts = {.application = "T1-cycle"};

	gh_vk_options_from_env(&opts);
	for (int i = 0; i < T1_CYCLES; i++) {
		struct gh_vk ctx;
		VkResult r = gh_vk_open(&ctx, &opts, stderr);

		if (r != VK_SUCCESS) {
			*detail = gh_vk_result_name(r);
			return 0;
		}
		gh_vk_close(&ctx);
	}
	*checksum = frame->properties.deviceID;  // the device answered, by id
	return 1;
}

int main(void)
{
	return gh_ladder_main("T1", cycles);
}
