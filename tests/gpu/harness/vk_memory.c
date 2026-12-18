// SPDX-License-Identifier: MIT
//
// Memory types, host-visible buffers and one-shot command submission for the
// GPU test ladder (harness.h).
#include <string.h>

#include "harness.h"

int gh_find_memory_type(const VkPhysicalDeviceMemoryProperties *mem,
			uint32_t type_bits, VkMemoryPropertyFlags wanted)
{
	for (uint32_t i = 0; i < mem->memoryTypeCount && i < 32u; i++) {
		VkMemoryPropertyFlags have = mem->memoryTypes[i].propertyFlags;

		if ((type_bits & (1u << i)) && (have & wanted) == wanted)
			return (int)i;
	}
	return -1;
}

// host_memory_type picks memory the host can map for a buffer with the given
// requirements: coherent when there is such a type, else plain host-visible.
// coherent says which one was taken.
static int host_memory_type(const struct gh_vk *ctx, uint32_t type_bits,
			    int *coherent)
{
	const VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
	int i = gh_find_memory_type(&ctx->memory, type_bits,
				    visible | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

	*coherent = i >= 0;
	if (i < 0)
		i = gh_find_memory_type(&ctx->memory, type_bits, visible);
	return i;
}

// bind_host_memory allocates host-visible memory for b->buffer, binds it and
// maps the whole of it.
static VkResult bind_host_memory(struct gh_vk *ctx, struct gh_buffer *b)
{
	VkMemoryRequirements req;
	VkMemoryAllocateInfo info = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	VkResult r;
	int type;

	ctx->fn.vkGetBufferMemoryRequirements(ctx->device, b->buffer, &req);
	type = host_memory_type(ctx, req.memoryTypeBits, &b->coherent);
	if (type < 0)
		return VK_ERROR_FEATURE_NOT_PRESENT;
	info.allocationSize = req.size;
	info.memoryTypeIndex = (uint32_t)type;
	r = ctx->fn.vkAllocateMemory(ctx->device, &info, NULL, &b->memory);
	if (r == VK_SUCCESS)
		r = ctx->fn.vkBindBufferMemory(ctx->device, b->buffer, b->memory, 0);
	if (r == VK_SUCCESS)
		r = ctx->fn.vkMapMemory(ctx->device, b->memory, 0, VK_WHOLE_SIZE,
					0, &b->map);
	return r;
}

VkResult gh_buffer_create(struct gh_vk *ctx, VkDeviceSize size,
			  VkBufferUsageFlags usage, struct gh_buffer *out)
{
	VkBufferCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
		.size = size,
		.usage = usage,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE,
	};
	VkResult r;

	memset(out, 0, sizeof *out);
	out->size = size;
	r = ctx->fn.vkCreateBuffer(ctx->device, &info, NULL, &out->buffer);
	if (r == VK_SUCCESS)
		r = bind_host_memory(ctx, out);
	if (r != VK_SUCCESS)
		gh_buffer_destroy(ctx, out);
	return r;
}

void gh_buffer_destroy(struct gh_vk *ctx, struct gh_buffer *b)
{
	if (b->map)
		ctx->fn.vkUnmapMemory(ctx->device, b->memory);
	if (b->buffer)
		ctx->fn.vkDestroyBuffer(ctx->device, b->buffer, NULL);
	if (b->memory)
		ctx->fn.vkFreeMemory(ctx->device, b->memory, NULL);
	memset(b, 0, sizeof *b);
}

// whole_range is the mapped range covering all of b's memory.
static VkMappedMemoryRange whole_range(const struct gh_buffer *b)
{
	VkMappedMemoryRange range = {
		.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
		.memory = b->memory,
		.offset = 0,
		.size = VK_WHOLE_SIZE,
	};

	return range;
}

VkResult gh_buffer_flush(struct gh_vk *ctx, const struct gh_buffer *b)
{
	VkMappedMemoryRange range = whole_range(b);

	if (b->coherent)
		return VK_SUCCESS;
	return ctx->fn.vkFlushMappedMemoryRanges(ctx->device, 1, &range);
}

VkResult gh_buffer_invalidate(struct gh_vk *ctx, const struct gh_buffer *b)
{
	VkMappedMemoryRange range = whole_range(b);

	if (b->coherent)
		return VK_SUCCESS;
	return ctx->fn.vkInvalidateMappedMemoryRanges(ctx->device, 1, &range);
}

// gh_once is the command pool, buffer and fence of one gh_submit_once.
struct gh_once {
	VkCommandPool pool;
	VkCommandBuffer cmd;
	VkFence fence;
};

// once_create makes a transient pool, one primary command buffer and a fence.
static VkResult once_create(struct gh_vk *ctx, struct gh_once *o)
{
	VkCommandPoolCreateInfo pool = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
		.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
		.queueFamilyIndex = ctx->queue_family,
	};
	VkCommandBufferAllocateInfo alloc = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
		.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
		.commandBufferCount = 1,
	};
	VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	VkResult r = ctx->fn.vkCreateCommandPool(ctx->device, &pool, NULL, &o->pool);

	alloc.commandPool = o->pool;
	if (r == VK_SUCCESS)
		r = ctx->fn.vkAllocateCommandBuffers(ctx->device, &alloc, &o->cmd);
	if (r == VK_SUCCESS)
		r = ctx->fn.vkCreateFence(ctx->device, &fence, NULL, &o->fence);
	return r;
}

// once_destroy frees what once_create made; safe on a partly made gh_once.
static void once_destroy(struct gh_vk *ctx, struct gh_once *o)
{
	if (o->fence)
		ctx->fn.vkDestroyFence(ctx->device, o->fence, NULL);
	if (o->cmd)
		ctx->fn.vkFreeCommandBuffers(ctx->device, o->pool, 1, &o->cmd);
	if (o->pool)
		ctx->fn.vkDestroyCommandPool(ctx->device, o->pool, NULL);
}

// once_record_and_submit records with record, submits and waits on the fence.
static VkResult once_record_and_submit(struct gh_vk *ctx, struct gh_once *o,
				       gh_record_fn record, void *user,
				       uint32_t timeout_ms)
{
	VkCommandBufferBeginInfo begin = {
		.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
		.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
	};
	VkSubmitInfo submit = {
		.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
		.commandBufferCount = 1,
		.pCommandBuffers = &o->cmd,
	};
	VkResult r = ctx->fn.vkBeginCommandBuffer(o->cmd, &begin);

	if (r != VK_SUCCESS)
		return r;
	record(ctx, o->cmd, user);
	r = ctx->fn.vkEndCommandBuffer(o->cmd);
	if (r == VK_SUCCESS)
		r = ctx->fn.vkQueueSubmit(ctx->queue, 1, &submit, o->fence);
	if (r == VK_SUCCESS)
		r = ctx->fn.vkWaitForFences(ctx->device, 1, &o->fence, VK_TRUE,
					    (uint64_t)timeout_ms * 1000000u);
	return r;
}

VkResult gh_submit_once(struct gh_vk *ctx, gh_record_fn record, void *user,
			uint32_t timeout_ms)
{
	struct gh_once o = {0};
	VkResult r = once_create(ctx, &o);

	if (r == VK_SUCCESS)
		r = once_record_and_submit(ctx, &o, record, user, timeout_ms);
	if (r == VK_TIMEOUT)
		return r;  // the GPU still owns the buffer: leak it, never free it
	once_destroy(ctx, &o);
	return r;
}
