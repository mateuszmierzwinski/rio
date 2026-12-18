// SPDX-License-Identifier: MIT
//
// T3 (plan A7.5, D2.3): the transfer path. The GPU fills the first half of a
// source buffer (vkCmdFillBuffer), the host writes the second half, and the
// GPU copies the whole source into a destination (vkCmdCopyBuffer). Every
// word of the destination is checked: the filled half proves fill, the host
// half proves the copy moved real data, and the hash is diffed with Linux.
#include "ladder.h"

#define T3_WORDS (64u * 1024u)  // 256 KiB: big enough for several DMA bursts
#define T3_FILL 0xc0ffee00u

// t3_bufs are the two buffers the recording works on.
struct t3_bufs {
	struct gh_buffer src, dst;
};

// host_word is the value the host writes at index i of the second half.
static uint32_t host_word(uint32_t i) { return i ^ 0x5a5a5a5au; }

// record fills, makes the fill visible to the copy, copies, and makes the
// copy visible to the host.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct t3_bufs *b = user;
	VkBufferCopy region = {.size = T3_WORDS * 4u};
	VkMemoryBarrier fill_done = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				     .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
				     .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
	VkMemoryBarrier copy_done = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				     .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
				     .dstAccessMask = VK_ACCESS_HOST_READ_BIT};

	ctx->fn.vkCmdFillBuffer(cmd, b->src.buffer, 0, T3_WORDS * 2u, T3_FILL);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
				     0, 1, &fill_done, 0, NULL, 0, NULL);
	ctx->fn.vkCmdCopyBuffer(cmd, b->src.buffer, b->dst.buffer, 1, &region);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				     0, 1, &copy_done, 0, NULL, 0, NULL);
}

// prepare writes the host half of src and poisons dst, so a copy that never
// happens cannot pass.
static VkResult prepare(struct gh_vk *ctx, struct t3_bufs *b)
{
	uint32_t *s = b->src.map, *d = b->dst.map;

	for (uint32_t i = 0; i < T3_WORDS; i++) {
		s[i] = i < T3_WORDS / 2u ? 0u : host_word(i);
		d[i] = 0xdeadbeefu;
	}
	VkResult r = gh_buffer_flush(ctx, &b->src);
	return r == VK_SUCCESS ? gh_buffer_flush(ctx, &b->dst) : r;
}

// count_bad counts destination words that are not what fill + copy make.
static uint32_t count_bad(const struct t3_bufs *b)
{
	const uint32_t *d = b->dst.map;
	uint32_t bad = 0;

	for (uint32_t i = 0; i < T3_WORDS; i++)
		bad += d[i] != (i < T3_WORDS / 2u ? T3_FILL : host_word(i));
	return bad;
}

// run makes the buffers, records and submits, and checks the destination.
static int run(struct gh_vk *ctx, struct t3_bufs *b, uint64_t *checksum, const char **detail)
{
	const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	VkResult r = gh_buffer_create(ctx, T3_WORDS * 4u, usage, &b->src);

	if (r == VK_SUCCESS)
		r = gh_buffer_create(ctx, T3_WORDS * 4u, usage, &b->dst);
	if (r == VK_SUCCESS)
		r = prepare(ctx, b);
	if (r == VK_SUCCESS)
		r = gh_submit_once(ctx, record, b, GH_SUBMIT_TIMEOUT_MS);
	if (r == VK_SUCCESS)
		r = gh_buffer_invalidate(ctx, &b->dst);
	if (r != VK_SUCCESS) {
		*detail = gh_vk_result_name(r);
		return 0;
	}
	*checksum = gh_fnv1a64(GH_FNV_OFFSET, b->dst.map, T3_WORDS * 4u);
	*detail = count_bad(b) ? "destination differs from fill + copy" : "";
	return count_bad(b) == 0;
}

// body runs T3 and frees the buffers whatever happened.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct t3_bufs b = {0};
	int pass = run(ctx, &b, checksum, detail);

	gh_buffer_destroy(ctx, &b.src);
	gh_buffer_destroy(ctx, &b.dst);
	return pass;
}

int main(void)
{
	return gh_ladder_main("T3", body);
}
