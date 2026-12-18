// SPDX-License-Identifier: MIT
//
// The harness's own check against a real Vulkan driver: open a headless
// context, fill a host-visible buffer on the device with vkCmdFillBuffer and
// read it back. Exercises the loader, instance, device, memory and one-shot
// submission paths T1..T7 are built on. RIO_VK_DEVICE picks the device.
//
// Exit status: 0 pass, 1 a check failed, 77 no Vulkan loader or no device
// (the automake "skipped" code; a test runner must not read it as a pass).
#include <stdio.h>
#include <string.h>

#include "harness.h"

// FILL_WORDS is the buffer length in 32-bit words; FILL_VALUE is written.
#define FILL_WORDS 4096u
#define FILL_VALUE 0x5a5aa5a5u
// SUBMIT_TIMEOUT_MS is far beyond what filling 16 KiB takes anywhere.
#define SUBMIT_TIMEOUT_MS 10000u

// fill_args is what record_fill records against.
struct fill_args {
	VkBuffer buffer;
};

// record_fill fills the whole buffer and makes the write visible to the host.
static void record_fill(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	const struct fill_args *a = user;
	VkMemoryBarrier barrier = {
		.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_HOST_READ_BIT,
	};

	ctx->fn.vkCmdFillBuffer(cmd, a->buffer, 0, VK_WHOLE_SIZE, FILL_VALUE);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
				     VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier,
				     0, NULL, 0, NULL);
}

// count_filled returns how many words of b hold FILL_VALUE.
static uint32_t count_filled(const struct gh_buffer *b)
{
	const uint32_t *w = b->map;
	uint32_t n = 0;

	for (uint32_t i = 0; i < FILL_WORDS; i++)
		n += w[i] == FILL_VALUE;
	return n;
}

// fill_and_check runs the fill on ctx's device and checks every word.
static int fill_and_check(struct gh_vk *ctx)
{
	struct gh_buffer b;
	struct fill_args args;
	VkResult r = gh_buffer_create(ctx, FILL_WORDS * 4u,
				      VK_BUFFER_USAGE_TRANSFER_DST_BIT, &b);
	uint32_t filled = 0;

	if (r != VK_SUCCESS) {
		fprintf(stderr, "buffer: %s\n", gh_vk_result_name(r));
		return 1;
	}
	memset(b.map, 0, FILL_WORDS * 4u);
	args.buffer = b.buffer;
	r = gh_buffer_flush(ctx, &b);
	if (r == VK_SUCCESS)
		r = gh_submit_once(ctx, record_fill, &args, SUBMIT_TIMEOUT_MS);
	if (r == VK_SUCCESS)
		r = gh_buffer_invalidate(ctx, &b);
	if (r == VK_SUCCESS)
		filled = count_filled(&b);
	printf("fill: %s, %u/%u words, %s memory\n", gh_vk_result_name(r), filled,
	       FILL_WORDS, b.coherent ? "coherent" : "non-coherent");
	gh_buffer_destroy(ctx, &b);
	return (r == VK_SUCCESS && filled == FILL_WORDS) ? 0 : 1;
}

int main(void)
{
	struct gh_vk ctx;
	struct gh_vk_options opts = {.application = "rio-harness-selftest"};
	VkResult r;
	int rc;

	gh_vk_options_from_env(&opts);
	r = gh_vk_open(&ctx, &opts, stderr);
	if (r == VK_ERROR_INITIALIZATION_FAILED || r == VK_ERROR_INCOMPATIBLE_DRIVER)
		return 77;
	if (r != VK_SUCCESS) {
		fprintf(stderr, "open: %s\n", gh_vk_result_name(r));
		return 1;
	}
	printf("device: %s (vendor 0x%04x, device 0x%04x), queue family %u, flags 0x%x\n",
	       ctx.properties.deviceName, ctx.properties.vendorID,
	       ctx.properties.deviceID, ctx.queue_family, ctx.queue_flags);
	rc = fill_and_check(&ctx);
	gh_vk_close(&ctx);
	gh_vk_close(&ctx);  // a second close must be harmless
	return rc;
}
