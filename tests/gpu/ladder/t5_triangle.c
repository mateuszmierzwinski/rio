// SPDX-License-Identifier: MIT
//
// T5 (plan A7.7, D2.5): an offscreen triangle, read back. Rendered ten times
// in one run; every render must give the same checksum (the plan's "stable
// across 10 runs"), the corner must keep the clear colour and the centre must
// be covered by the triangle, so a blank or garbage image cannot pass as
// "stable". RIO_GPU_OUT=<dir> also writes the image as <dir>/t5.ppm.
#include <stdio.h>
#include <stdlib.h>

#include "ladder.h"
#include "tests/gpu/shaders/triangle_frag.h"
#include "tests/gpu/shaders/triangle_vert.h"

#define T5_SIZE 256u
#define T5_RUNS 10
#define T5_BYTES (T5_SIZE * T5_SIZE * 4u)

// t5 is everything one T5 run renders with.
struct t5 {
	struct gh_image image;
	struct gh_target target;
	struct gh_graphics pipe;
	struct gh_buffer readback;
};

// record clears to dark grey, draws the three built-in vertices and copies
// the image out.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct t5 *t = user;
	VkClearValue clear = {.color = {.float32 = {0.1f, 0.1f, 0.1f, 1.0f}}};
	VkRenderPassBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderPass = t->target.pass, .framebuffer = t->target.framebuffer,
		.renderArea = {{0, 0}, {T5_SIZE, T5_SIZE}}, .clearValueCount = 1, .pClearValues = &clear};

	ctx->fn.vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
	ctx->fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, t->pipe.pipeline);
	ctx->fn.vkCmdDraw(cmd, 3, 1, 0, 0);
	ctx->fn.vkCmdEndRenderPass(cmd);
	gh_record_readback(ctx, cmd, &t->image, &t->readback);
}

// setup makes the image, target, pipeline and readback buffer.
static VkResult setup(struct gh_vk *ctx, struct t5 *t)
{
	const struct gh_graphics_spec spec = {triangle_vert_spv, triangle_vert_spv_size,
					      triangle_frag_spv, triangle_frag_spv_size, 0, VK_NULL_HANDLE};
	VkResult r = gh_image_create(ctx, T5_SIZE, T5_SIZE, VK_FORMAT_R8G8B8A8_UNORM,
				     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &t->image);

	if (r == VK_SUCCESS)
		r = gh_target_create(ctx, &t->image, &t->target);
	if (r == VK_SUCCESS)
		r = gh_graphics_create(ctx, &t->target, &spec, &t->pipe);
	if (r == VK_SUCCESS)
		r = gh_buffer_create(ctx, T5_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &t->readback);
	return r;
}

// render_once draws and reads back; *sum is the image's checksum.
static VkResult render_once(struct gh_vk *ctx, struct t5 *t, uint64_t *sum)
{
	VkResult r = gh_submit_once(ctx, record, t, GH_SUBMIT_TIMEOUT_MS);

	if (r == VK_SUCCESS)
		r = gh_buffer_invalidate(ctx, &t->readback);
	if (r == VK_SUCCESS)
		*sum = gh_image_checksum(T5_SIZE, T5_SIZE, 4u, T5_SIZE * 4u, t->readback.map);
	return r;
}

// looks_right checks the corner is the clear colour (26 = 0.1 * 255,
// rounded) and the centre is not: the triangle covers it.
static const char *looks_right(const uint8_t *px)
{
	const uint8_t *corner = px;
	const uint8_t *centre = px + ((T5_SIZE / 2u) * T5_SIZE + T5_SIZE / 2u) * 4u;

	if (corner[0] != 26 || corner[1] != 26 || corner[2] != 26 || corner[3] != 255)
		return "corner pixel is not the clear colour";
	if (centre[0] == 26 && centre[1] == 26 && centre[2] == 26)
		return "centre pixel was not drawn";
	return "";
}

// save writes the image when RIO_GPU_OUT names a directory.
static void save(const uint8_t *px)
{
	const char *dir = getenv("RIO_GPU_OUT");
	char path[4096];

	if (dir && *dir && snprintf(path, sizeof path, "%s/t5.ppm", dir) < (int)sizeof path)
		gh_ppm_save(path, T5_SIZE, T5_SIZE, T5_SIZE * 4u, px);
}

// renders runs T5_RUNS renders and compares every checksum with the first.
static int renders(struct gh_vk *ctx, struct t5 *t, uint64_t *checksum, const char **detail)
{
	for (int i = 0; i < T5_RUNS; i++) {
		uint64_t sum = 0;
		VkResult r = render_once(ctx, t, &sum);

		if (r != VK_SUCCESS) {
			*detail = gh_vk_result_name(r);
			return 0;
		}
		if (i > 0 && sum != *checksum) {
			*detail = "checksum differs between renders";
			return 0;
		}
		*checksum = sum;
	}
	*detail = looks_right(t->readback.map);
	save(t->readback.map);
	return (*detail)[0] == '\0';
}

// body runs T5 and frees everything.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct t5 t = {0};
	VkResult r = setup(ctx, &t);
	int pass = 0;

	if (r == VK_SUCCESS)
		pass = renders(ctx, &t, checksum, detail);
	else
		*detail = gh_vk_result_name(r);
	gh_buffer_destroy(ctx, &t.readback);
	gh_graphics_destroy(ctx, &t.pipe);
	gh_target_destroy(ctx, &t.target);
	gh_image_destroy(ctx, &t.image);
	return pass;
}

int main(void)
{
	return gh_ladder_main("T5", body);
}
