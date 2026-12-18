// SPDX-License-Identifier: MIT
//
// T4 (plan A7.6, D2.4): a compute shader (tests/gpu/shaders/double.comp)
// doubles every element of a storage buffer. The count is deliberately not a
// multiple of the 64-wide workgroup, and sentinel words follow it, so the
// shader's bound (the push constant) is checked as well as the arithmetic.
#include "ladder.h"
#include "tests/gpu/shaders/double_comp.h"

#define T4_COUNT (1000000u + 37u)  // elements doubled
#define T4_GUARD 64u               // sentinel words after them
#define T4_SENTINEL 0xa5a5a5a5u
#define T4_LOCAL 64u               // double.comp's local_size_x

// T4 runs on these.
struct t4 {
	struct gh_buffer data;
	struct gh_compute pipe;
};

// record dispatches ceil(count/64) groups and makes the result host-visible.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct t4 *t = user;
	const uint32_t count = T4_COUNT;
	VkMemoryBarrier done = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
				.dstAccessMask = VK_ACCESS_HOST_READ_BIT};

	gh_compute_record(ctx, cmd, &t->pipe, &count, (T4_COUNT + T4_LOCAL - 1u) / T4_LOCAL, 1);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				     0, 1, &done, 0, NULL, 0, NULL);
}

// fill writes value i at index i and the sentinels after the count.
static void fill(uint32_t *w)
{
	for (uint32_t i = 0; i < T4_COUNT; i++)
		w[i] = i;
	for (uint32_t i = 0; i < T4_GUARD; i++)
		w[T4_COUNT + i] = T4_SENTINEL;
}

// check returns the detail of the first wrong word, or "" when all are right.
static const char *check(const uint32_t *w)
{
	for (uint32_t i = 0; i < T4_COUNT; i++) {
		if (w[i] != 2u * i)
			return "an element is not doubled";
	}
	for (uint32_t i = 0; i < T4_GUARD; i++) {
		if (w[T4_COUNT + i] != T4_SENTINEL)
			return "a word past the count was written (bound not honoured)";
	}
	return "";
}

// run builds, dispatches and checks; detail says what failed.
static int run(struct gh_vk *ctx, struct t4 *t, uint64_t *checksum, const char **detail)
{
	const struct gh_buffer *bufs[1] = {&t->data};
	VkResult r = gh_buffer_create(ctx, (T4_COUNT + T4_GUARD) * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &t->data);

	if (r == VK_SUCCESS) {
		fill(t->data.map);
		r = gh_buffer_flush(ctx, &t->data);
	}
	if (r == VK_SUCCESS)
		r = gh_compute_create(ctx, double_comp_spv, double_comp_spv_size, 4u, bufs, 1, &t->pipe);
	if (r == VK_SUCCESS)
		r = gh_submit_once(ctx, record, t, GH_SUBMIT_TIMEOUT_MS);
	if (r == VK_SUCCESS)
		r = gh_buffer_invalidate(ctx, &t->data);
	if (r != VK_SUCCESS) {
		*detail = gh_vk_result_name(r);
		return 0;
	}
	*checksum = gh_fnv1a64(GH_FNV_OFFSET, t->data.map, (T4_COUNT + T4_GUARD) * 4u);
	*detail = check(t->data.map);
	return (*detail)[0] == '\0';
}

// body runs T4 and frees everything.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct t4 t = {0};
	int pass = run(ctx, &t, checksum, detail);

	gh_compute_destroy(ctx, &t.pipe);
	gh_buffer_destroy(ctx, &t.data);
	return pass;
}

int main(void)
{
	return gh_ladder_main("T4", body);
}
