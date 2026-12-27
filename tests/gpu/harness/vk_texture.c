// SPDX-License-Identifier: MIT
//
// Textures for the GPU test ladder (harness.h gh_texture_*): an upload through
// a staging buffer with explicit layout transitions, a sampler and a set.
#include <string.h>

#include "harness.h"

// gh_upload is what one texture upload records.
struct gh_upload {
	const struct gh_image *image;
	const struct gh_buffer *staging;
};

// transition moves img between layouts with the given access and stages.
static void transition(struct gh_vk *ctx, VkCommandBuffer cmd, VkImage img, VkImageLayout from,
		       VkImageLayout to, VkAccessFlags src, VkAccessFlags dst,
		       VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage)
{
	VkImageMemoryBarrier b = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = src, .dstAccessMask = dst,
		.oldLayout = from, .newLayout = to, .image = img,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
	};

	ctx->fn.vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

// record_upload copies the staging buffer into the image and makes it
// readable by fragment shaders.
static void record_upload(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	const struct gh_upload *u = user;
	VkBufferImageCopy region = {
		.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
		.imageExtent = {u->image->width, u->image->height, 1},
	};

	transition(ctx, cmd, u->image->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		   0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	ctx->fn.vkCmdCopyBufferToImage(cmd, u->staging->buffer, u->image->image,
				       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
	transition(ctx, cmd, u->image->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
		   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

// upload stages the pixels and submits the copy.
static VkResult upload(struct gh_vk *ctx, const struct gh_image *img, const uint8_t *pixels)
{
	const VkDeviceSize bytes = (VkDeviceSize)img->width * img->height * 4u;
	struct gh_buffer staging;
	struct gh_upload u = {img, &staging};
	VkResult r = gh_buffer_create(ctx, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &staging);

	if (r != VK_SUCCESS)
		return r;
	memcpy(staging.map, pixels, (size_t)bytes);
	r = gh_buffer_flush(ctx, &staging);
	if (r == VK_SUCCESS)
		r = gh_submit_once(ctx, record_upload, &u, 10000u);
	if (r != VK_TIMEOUT)
		gh_buffer_destroy(ctx, &staging);  // on a timeout the GPU may still read it
	return r;
}

// make_sampler is nearest filtering, clamped at the edges: the result depends
// least on how a driver rounds a filter.
static VkResult make_sampler(struct gh_vk *ctx, VkFilter filter, VkSampler *out)
{
	VkSamplerCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
		.magFilter = filter, .minFilter = filter,
		.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
		.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
		.maxLod = 0.0f,
	};

	return ctx->fn.vkCreateSampler(ctx->device, &info, NULL, out);
}

// make_set makes the layout, pool and set, and points binding 0 at the image.
static VkResult make_set(struct gh_vk *ctx, struct gh_texture *t)
{
	VkDescriptorSetLayoutBinding bind = {.binding = 0, .descriptorCount = 1,
		.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
	VkDescriptorSetLayoutCreateInfo layout = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.bindingCount = 1, .pBindings = &bind};
	VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
	VkDescriptorPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
		.maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &size};
	VkDescriptorSetAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorSetCount = 1, .pSetLayouts = &t->set_layout};
	VkDescriptorImageInfo image = {t->sampler, t->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 0,
		.descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &image};
	VkResult r = ctx->fn.vkCreateDescriptorSetLayout(ctx->device, &layout, NULL, &t->set_layout);

	if (r == VK_SUCCESS)
		r = ctx->fn.vkCreateDescriptorPool(ctx->device, &pool, NULL, &t->pool);
	alloc.descriptorPool = t->pool;
	if (r == VK_SUCCESS)
		r = ctx->fn.vkAllocateDescriptorSets(ctx->device, &alloc, &t->set);
	write.dstSet = t->set;
	if (r == VK_SUCCESS)
		ctx->fn.vkUpdateDescriptorSets(ctx->device, 1, &write, 0, NULL);
	return r;
}

void gh_record_texture_update(struct gh_vk *ctx, VkCommandBuffer cmd, const struct gh_texture *t,
			      const struct gh_buffer *staging, const struct gh_part *part)
{
	VkBufferImageCopy region = {
		.bufferOffset = part->offset,
		.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
		.imageOffset = {(int32_t)part->x, (int32_t)part->y, 0},
		.imageExtent = {part->width, part->height, 1},
	};

	transition(ctx, cmd, t->image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
		   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
	ctx->fn.vkCmdCopyBufferToImage(cmd, staging->buffer, t->image.image,
				       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
	transition(ctx, cmd, t->image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
		   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

VkResult gh_texture_create(struct gh_vk *ctx, uint32_t width, uint32_t height, const uint8_t *rgba,
			   struct gh_texture *out)
{
	return gh_texture_create_as(ctx, width, height, VK_FORMAT_R8G8B8A8_UNORM, rgba, out);
}

VkResult gh_texture_create_as(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
			      const uint8_t *pixels, struct gh_texture *out)
{
	return gh_texture_create_filtered(ctx, width, height, format, VK_FILTER_NEAREST, pixels, out);
}

VkResult gh_texture_create_filtered(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
				    VkFilter filter, const uint8_t *pixels, struct gh_texture *out)
{
	VkResult r;

	memset(out, 0, sizeof *out);
	r = gh_image_create(ctx, width, height, format,
			    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &out->image);
	if (r == VK_SUCCESS)
		r = upload(ctx, &out->image, pixels);
	if (r == VK_SUCCESS)
		r = make_sampler(ctx, filter, &out->sampler);
	if (r == VK_SUCCESS)
		r = make_set(ctx, out);
	if (r != VK_SUCCESS && r != VK_TIMEOUT)
		gh_texture_destroy(ctx, out);
	return r;
}

// record_readable makes an imported image readable by fragment shaders. What
// its memory holds is kept: the layout is this side's book-keeping.
static void record_readable(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	const struct gh_image *img = user;

	transition(ctx, cmd, img->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
		   VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

VkResult gh_texture_import(struct gh_vk *ctx, int dmabuf, const struct gh_layout *at, VkFormat format,
			   VkFilter filter, struct gh_texture *out)
{
	VkResult r;

	memset(out, 0, sizeof *out);
	r = gh_image_import(ctx, dmabuf, at, format, VK_IMAGE_USAGE_SAMPLED_BIT, &out->image);
	if (r == VK_SUCCESS)
		r = gh_submit_once(ctx, record_readable, &out->image, 10000u);
	if (r == VK_SUCCESS)
		r = make_sampler(ctx, filter, &out->sampler);
	if (r == VK_SUCCESS)
		r = make_set(ctx, out);
	if (r != VK_SUCCESS && r != VK_TIMEOUT)
		gh_texture_destroy(ctx, out);
	return r;
}

void gh_texture_destroy(struct gh_vk *ctx, struct gh_texture *t)
{
	if (t->pool)
		ctx->fn.vkDestroyDescriptorPool(ctx->device, t->pool, NULL);
	if (t->set_layout)
		ctx->fn.vkDestroyDescriptorSetLayout(ctx->device, t->set_layout, NULL);
	if (t->sampler)
		ctx->fn.vkDestroySampler(ctx->device, t->sampler, NULL);
	gh_image_destroy(ctx, &t->image);
	memset(t, 0, sizeof *t);
}
