// SPDX-License-Identifier: MIT
//
// One picture, drawn offscreen and read back (harness.h gh_scene_*): what T5,
// T6 and show have in common.
#include <string.h>

#include "harness.h"

// record clears, draws the scene's vertices and copies the image out.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct gh_scene *s = user;
	VkClearValue clear = {.color = s->clear};
	VkRenderPassBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
		.renderPass = s->target.pass, .framebuffer = s->target.framebuffer,
		.renderArea = {{0, 0}, {s->image.width, s->image.height}}, .clearValueCount = 1, .pClearValues = &clear};

	ctx->fn.vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
	ctx->fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s->pipe.pipeline);
	if (s->set != VK_NULL_HANDLE)
		ctx->fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s->pipe.layout, 0, 1,
						&s->set, 0, NULL);
	ctx->fn.vkCmdDraw(cmd, s->vertices, 1, 0, 0);
	ctx->fn.vkCmdEndRenderPass(cmd);
	gh_record_readback(ctx, cmd, &s->image, &s->readback);
}

VkResult gh_scene_create(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
			 const struct gh_graphics_spec *spec, struct gh_scene *out)
{
	VkResult r;

	memset(out, 0, sizeof *out);
	r = gh_image_create(ctx, width, height, format,
			    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &out->image);
	if (r == VK_SUCCESS)
		r = gh_target_create(ctx, &out->image, &out->target);
	if (r == VK_SUCCESS)
		r = gh_graphics_create(ctx, &out->target, spec, &out->pipe);
	if (r == VK_SUCCESS)
		r = gh_buffer_create(ctx, (VkDeviceSize)width * height * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
				     &out->readback);
	if (r != VK_SUCCESS)
		gh_scene_destroy(ctx, out);
	return r;
}

VkResult gh_scene_render(struct gh_vk *ctx, struct gh_scene *s, uint32_t timeout_ms)
{
	VkResult r = gh_submit_once(ctx, record, s, timeout_ms);

	return r == VK_SUCCESS ? gh_buffer_invalidate(ctx, &s->readback) : r;
}

void gh_scene_destroy(struct gh_vk *ctx, struct gh_scene *s)
{
	gh_buffer_destroy(ctx, &s->readback);
	gh_graphics_destroy(ctx, &s->pipe);
	gh_target_destroy(ctx, &s->target);
	gh_image_destroy(ctx, &s->image);
	memset(s, 0, sizeof *s);
}
