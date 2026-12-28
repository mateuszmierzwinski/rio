// SPDX-License-Identifier: MIT
//
// Images, render targets and readback for the GPU test ladder (harness.h).
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "harness.h"

// image_memory_type prefers device-local memory the image allows, else any.
static int image_memory_type(const struct gh_vk *ctx, uint32_t type_bits)
{
	int i = gh_find_memory_type(&ctx->memory, type_bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

	return i >= 0 ? i : gh_find_memory_type(&ctx->memory, type_bits, 0);
}

// bind_image_memory allocates and binds the image's memory.
static VkResult bind_image_memory(struct gh_vk *ctx, struct gh_image *img)
{
	VkMemoryRequirements req;
	VkMemoryAllocateInfo info = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	VkResult r;
	int type;

	ctx->fn.vkGetImageMemoryRequirements(ctx->device, img->image, &req);
	type = image_memory_type(ctx, req.memoryTypeBits);
	if (type < 0)
		return VK_ERROR_FEATURE_NOT_PRESENT;
	info.allocationSize = req.size;
	info.memoryTypeIndex = (uint32_t)type;
	r = ctx->fn.vkAllocateMemory(ctx->device, &info, NULL, &img->memory);
	return r == VK_SUCCESS ? ctx->fn.vkBindImageMemory(ctx->device, img->image, img->memory, 0) : r;
}

// make_view makes a 2D colour view of the whole image.
static VkResult make_view(struct gh_vk *ctx, struct gh_image *img)
{
	VkImageViewCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
		.image = img->image,
		.viewType = VK_IMAGE_VIEW_TYPE_2D,
		.format = img->format,
		.subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
	};

	return ctx->fn.vkCreateImageView(ctx->device, &info, NULL, &img->view);
}

VkResult gh_image_create(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
			 VkImageUsageFlags usage, struct gh_image *out)
{
	VkImageCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
		.imageType = VK_IMAGE_TYPE_2D,
		.format = format,
		.extent = {width, height, 1},
		.mipLevels = 1,
		.arrayLayers = 1,
		.samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL,
		.usage = usage,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
	};
	VkResult r;

	memset(out, 0, sizeof *out);
	*out = (struct gh_image){.width = width, .height = height, .format = format};
	r = ctx->fn.vkCreateImage(ctx->device, &info, NULL, &out->image);
	if (r == VK_SUCCESS)
		r = bind_image_memory(ctx, out);
	if (r == VK_SUCCESS)
		r = make_view(ctx, out);
	if (r != VK_SUCCESS)
		gh_image_destroy(ctx, out);
	return r;
}

// import_memory makes the image's memory the descriptor's (a duplicate of it:
// Vulkan takes the duplicate when the import works) and binds the image
// `offset` bytes into it. The offset is
// given at the bind and not as the plane's (VkSubresourceLayout.offset), which
// Mesa's PowerVR driver as released reads the row pitch of and nothing else: a
// picture that began inside a page was sampled from the page's start
// (2026-12-27; RIO's patch 0008 makes the driver take the plane's offset, and
// this way works with and without it).
//
// **No more is asked for than the buffer holds, when the picture lies within
// it.** The driver says an image needs its bytes rounded up to a page, and
// refuses an import whose size, rounded up again, is more than the buffer's.
// A picture that begins inside a page (a window's, in a surface shared by
// many) then asked for a page the buffer never had, though every byte it is
// read from is there: VK_ERROR_INVALID_EXTERNAL_HANDLE, and a display server
// that copied every window's pixels each frame instead (2026-12-27). `used`
// is the bytes from the buffer's start to the picture's last.
static VkDeviceSize size_to_ask(int dmabuf, VkDeviceSize wanted, VkDeviceSize used)
{
	off_t has = lseek(dmabuf, 0, SEEK_END);

	return has > 0 && wanted > (VkDeviceSize)has && used <= (VkDeviceSize)has ? (VkDeviceSize)has : wanted;
}

static VkResult import_memory(struct gh_vk *ctx, struct gh_image *img, int dmabuf, VkDeviceSize offset,
			      VkDeviceSize used)
{
	VkImportMemoryFdInfoKHR from = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
		.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, .fd = dup(dmabuf)};
	VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &from};
	VkMemoryRequirements need;
	VkResult r;
	int type;

	ctx->fn.vkGetImageMemoryRequirements(ctx->device, img->image, &need);
	type = image_memory_type(ctx, need.memoryTypeBits);
	alloc.allocationSize = size_to_ask(dmabuf, need.size + offset, used);
	alloc.memoryTypeIndex = (uint32_t)(type < 0 ? 0 : type);
	r = from.fd >= 0 && type >= 0 ? ctx->fn.vkAllocateMemory(ctx->device, &alloc, NULL, &img->memory)
				      : VK_ERROR_INVALID_EXTERNAL_HANDLE;
	if (r != VK_SUCCESS && from.fd >= 0)
		close(from.fd);
	return r == VK_SUCCESS ? ctx->fn.vkBindImageMemory(ctx->device, img->image, img->memory, offset) : r;
}

// The bytes from a picture's first to its last, in its rows as they lie (four
// bytes a pixel: the formats imported here).
static VkDeviceSize picture_bytes(const struct gh_layout *at)
{
	VkDeviceSize row = at->row_pitch != 0 ? at->row_pitch : (VkDeviceSize)at->width * 4u;

	return at->height == 0 ? 0 : row * (at->height - 1u) + (VkDeviceSize)at->width * 4u;
}

VkResult gh_image_import(struct gh_vk *ctx, int dmabuf, const struct gh_layout *at, VkFormat format,
			 VkImageUsageFlags usage, struct gh_image *out)
{
	VkSubresourceLayout rows = {.rowPitch = at->row_pitch};
	VkImageDrmFormatModifierExplicitCreateInfoEXT linear = {
		.sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
		.drmFormatModifier = 0, .drmFormatModifierPlaneCount = 1, .pPlaneLayouts = &rows};
	VkExternalMemoryImageCreateInfo external = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
		.pNext = &linear, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
	VkImageCreateInfo info = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &external,
		.imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {at->width, at->height, 1},
		.mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT, .usage = usage};
	VkResult r;

	*out = (struct gh_image){.width = at->width, .height = at->height, .format = format};
	r = ctx->fn.vkCreateImage(ctx->device, &info, NULL, &out->image);
	if (r == VK_SUCCESS)
		r = import_memory(ctx, out, dmabuf, at->offset, at->offset + picture_bytes(at));
	if (r == VK_SUCCESS)
		r = make_view(ctx, out);
	if (r != VK_SUCCESS)
		gh_image_destroy(ctx, out);
	return r;
}

void gh_image_destroy(struct gh_vk *ctx, struct gh_image *img)
{
	if (img->view)
		ctx->fn.vkDestroyImageView(ctx->device, img->view, NULL);
	if (img->image)
		ctx->fn.vkDestroyImage(ctx->device, img->image, NULL);
	if (img->memory)
		ctx->fn.vkFreeMemory(ctx->device, img->memory, NULL);
	memset(img, 0, sizeof *img);
}

// make_pass is one colour attachment: cleared, stored, then left ready to be
// copied out; the external dependency orders the store before that copy.
static VkResult make_pass(struct gh_vk *ctx, VkFormat format, VkRenderPass *pass)
{
	VkAttachmentDescription colour = {
		.format = format, .samples = VK_SAMPLE_COUNT_1_BIT,
		.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
		.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
	};
	VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
				    .colorAttachmentCount = 1, .pColorAttachments = &ref};
	VkSubpassDependency after = {
		.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
		.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
		.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
		.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
	};
	VkRenderPassCreateInfo info = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
				       .attachmentCount = 1, .pAttachments = &colour, .subpassCount = 1,
				       .pSubpasses = &sub, .dependencyCount = 1, .pDependencies = &after};

	return ctx->fn.vkCreateRenderPass(ctx->device, &info, NULL, pass);
}

VkResult gh_target_create(struct gh_vk *ctx, const struct gh_image *img, struct gh_target *out)
{
	VkFramebufferCreateInfo fb = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
				      .attachmentCount = 1, .pAttachments = &img->view,
				      .width = img->width, .height = img->height, .layers = 1};
	VkResult r;

	memset(out, 0, sizeof *out);
	out->width = img->width;
	out->height = img->height;
	r = make_pass(ctx, img->format, &out->pass);
	fb.renderPass = out->pass;
	if (r == VK_SUCCESS)
		r = ctx->fn.vkCreateFramebuffer(ctx->device, &fb, NULL, &out->framebuffer);
	if (r != VK_SUCCESS)
		gh_target_destroy(ctx, out);
	return r;
}

void gh_target_destroy(struct gh_vk *ctx, struct gh_target *t)
{
	if (t->framebuffer)
		ctx->fn.vkDestroyFramebuffer(ctx->device, t->framebuffer, NULL);
	if (t->pass)
		ctx->fn.vkDestroyRenderPass(ctx->device, t->pass, NULL);
	memset(t, 0, sizeof *t);
}

void gh_record_readback(struct gh_vk *ctx, VkCommandBuffer cmd, const struct gh_image *img,
			const struct gh_buffer *buf)
{
	VkBufferImageCopy region = {
		.imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
		.imageExtent = {img->width, img->height, 1},
	};
	VkMemoryBarrier done = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
				.dstAccessMask = VK_ACCESS_HOST_READ_BIT};

	ctx->fn.vkCmdCopyImageToBuffer(cmd, img->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf->buffer,
				       1, &region);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				     0, 1, &done, 0, NULL, 0, NULL);
}
