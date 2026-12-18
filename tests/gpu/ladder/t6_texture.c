// SPDX-License-Identifier: MIT
//
// T6 (plan A7.8, D2.6): a textured quad blended over the background. A 64x64
// checkerboard of opaque orange and half-transparent cyan (8x8-texel cells)
// is sampled (nearest) onto a centred quad covering pixels 64..191 of a
// 256x256 target cleared to (51, 51, 153), with source-alpha blending.
// Ten renders must agree, and three pixels are checked against values worked
// out by hand: the clear colour outside, exact orange in an opaque cell, and
// the blend in a translucent one. RIO_GPU_OUT=<dir> writes <dir>/t6.ppm.
#include <stdio.h>
#include <stdlib.h>

#include "ladder.h"
#include "tests/gpu/shaders/quad_vert.h"
#include "tests/gpu/shaders/textured_frag.h"

#define T6_SIZE 256u
#define T6_TEX 64u
#define T6_RUNS 10
#define T6_BYTES (T6_SIZE * T6_SIZE * 4u)

// t6 is what one T6 run renders with.
struct t6 {
	struct gh_texture tex;
	struct gh_image image;
	struct gh_target target;
	struct gh_graphics pipe;
	struct gh_buffer readback;
};

// checker fills the texture: even cells opaque orange, odd cells cyan, a=128.
static void checker(uint8_t *px)
{
	static const uint8_t orange[4] = {255, 128, 0, 255}, cyan[4] = {0, 200, 255, 128};

	for (uint32_t y = 0; y < T6_TEX; y++) {
		for (uint32_t x = 0; x < T6_TEX; x++) {
			const uint8_t *c = ((x / 8u + y / 8u) % 2u) ? cyan : orange;

			for (int k = 0; k < 4; k++)
				px[(y * T6_TEX + x) * 4u + (uint32_t)k] = c[k];
		}
	}
}

// record clears, draws the quad with the texture bound, and copies out.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct t6 *t = user;
	VkClearValue clear = {.color = {.float32 = {0.2f, 0.2f, 0.6f, 1.0f}}};
	VkRenderPassBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderPass = t->target.pass, .framebuffer = t->target.framebuffer,
		.renderArea = {{0, 0}, {T6_SIZE, T6_SIZE}}, .clearValueCount = 1, .pClearValues = &clear};

	ctx->fn.vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
	ctx->fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, t->pipe.pipeline);
	ctx->fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, t->pipe.layout, 0, 1,
					&t->tex.set, 0, NULL);
	ctx->fn.vkCmdDraw(cmd, 6, 1, 0, 0);
	ctx->fn.vkCmdEndRenderPass(cmd);
	gh_record_readback(ctx, cmd, &t->image, &t->readback);
}

// setup makes the texture, target, pipeline and readback buffer.
static VkResult setup(struct gh_vk *ctx, struct t6 *t)
{
	static uint8_t texels[T6_TEX * T6_TEX * 4u];
	struct gh_graphics_spec spec = {quad_vert_spv, quad_vert_spv_size, textured_frag_spv,
					textured_frag_spv_size, 1, VK_NULL_HANDLE};
	VkResult r;

	checker(texels);
	r = gh_texture_create(ctx, T6_TEX, T6_TEX, texels, &t->tex);
	spec.set_layout = t->tex.set_layout;
	if (r == VK_SUCCESS)
		r = gh_image_create(ctx, T6_SIZE, T6_SIZE, VK_FORMAT_R8G8B8A8_UNORM,
				    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &t->image);
	if (r == VK_SUCCESS)
		r = gh_target_create(ctx, &t->image, &t->target);
	if (r == VK_SUCCESS)
		r = gh_graphics_create(ctx, &t->target, &spec, &t->pipe);
	if (r == VK_SUCCESS)
		r = gh_buffer_create(ctx, T6_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &t->readback);
	return r;
}

// near is true when every channel of px is within 2 of want.
static int near(const uint8_t *px, const uint8_t want[4])
{
	for (int k = 0; k < 4; k++) {
		if (abs((int)px[k] - (int)want[k]) > 2)
			return 0;
	}
	return 1;
}

// looks_right checks three pixels against hand-computed values.
static const char *looks_right(const uint8_t *px)
{
	static const uint8_t clear[4] = {51, 51, 153, 255}, orange[4] = {255, 128, 0, 255};
	static const uint8_t blend[4] = {25, 126, 204, 255};  // cyan a=128/255 over clear; alpha ONE + (1-a)
	const uint8_t *at_opaque = px + ((64u + 8u) * T6_SIZE + 64u + 8u) * 4u;
	const uint8_t *at_blend = px + ((64u + 8u) * T6_SIZE + 64u + 24u) * 4u;

	if (!near(px, clear))
		return "outside the quad is not the clear colour";
	if (!near(at_opaque, orange))
		return "an opaque texel is not orange";
	if (!near(at_blend, blend))
		return "a translucent texel is not blended over the clear colour";
	return "";
}

// renders runs T6_RUNS renders and compares every checksum with the first.
static int renders(struct gh_vk *ctx, struct t6 *t, uint64_t *checksum, const char **detail)
{
	for (int i = 0; i < T6_RUNS; i++) {
		VkResult r = gh_submit_once(ctx, record, t, GH_SUBMIT_TIMEOUT_MS);
		uint64_t sum;

		if (r == VK_SUCCESS)
			r = gh_buffer_invalidate(ctx, &t->readback);
		if (r != VK_SUCCESS) {
			*detail = gh_vk_result_name(r);
			return 0;
		}
		sum = gh_image_checksum(T6_SIZE, T6_SIZE, 4u, T6_SIZE * 4u, t->readback.map);
		if (i > 0 && sum != *checksum) {
			*detail = "checksum differs between renders";
			return 0;
		}
		*checksum = sum;
	}
	*detail = looks_right(t->readback.map);
	return (*detail)[0] == '\0';
}

// save writes the image when RIO_GPU_OUT names a directory.
static void save(const uint8_t *px)
{
	const char *dir = getenv("RIO_GPU_OUT");
	char path[4096];

	if (dir && *dir && snprintf(path, sizeof path, "%s/t6.ppm", dir) < (int)sizeof path)
		gh_ppm_save(path, T6_SIZE, T6_SIZE, T6_SIZE * 4u, px);
}

// body runs T6 and frees everything.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct t6 t = {0};
	VkResult r = setup(ctx, &t);
	int pass = 0;

	if (r == VK_SUCCESS) {
		pass = renders(ctx, &t, checksum, detail);
		save(t.readback.map);
	} else {
		*detail = gh_vk_result_name(r);
	}
	gh_buffer_destroy(ctx, &t.readback);
	gh_graphics_destroy(ctx, &t.pipe);
	gh_target_destroy(ctx, &t.target);
	gh_image_destroy(ctx, &t.image);
	gh_texture_destroy(ctx, &t.tex);
	return pass;
}

int main(void)
{
	return gh_ladder_main("T6", body);
}
