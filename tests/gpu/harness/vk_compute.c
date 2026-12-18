// SPDX-License-Identifier: MIT
//
// Compute pipelines for the GPU test ladder (harness.h gh_compute_*): T4's
// doubling and T7's blur are both "storage buffers + push constants".
#include <string.h>

#include "harness.h"

// make_module wraps the SPIR-V in a shader module.
static VkResult make_module(struct gh_vk *ctx, const uint32_t *spv, size_t size,
			    struct gh_compute *c)
{
	VkShaderModuleCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
		.codeSize = size,
		.pCode = spv,
	};

	return ctx->fn.vkCreateShaderModule(ctx->device, &info, NULL, &c->module);
}

// make_layouts makes the set layout (n storage buffers at 0..n-1) and the
// pipeline layout with the push-constant range.
static VkResult make_layouts(struct gh_vk *ctx, uint32_t n, struct gh_compute *c)
{
	VkDescriptorSetLayoutBinding bind[GH_MAX_STORAGE_BUFFERS];
	VkDescriptorSetLayoutCreateInfo set = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
					       .bindingCount = n, .pBindings = bind};
	VkPushConstantRange push = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .size = c->push_size};
	VkPipelineLayoutCreateInfo layout = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
					     .setLayoutCount = 1, .pSetLayouts = &c->set_layout,
					     .pushConstantRangeCount = c->push_size ? 1u : 0u,
					     .pPushConstantRanges = &push};
	VkResult r;

	for (uint32_t i = 0; i < n; i++)
		bind[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
	r = ctx->fn.vkCreateDescriptorSetLayout(ctx->device, &set, NULL, &c->set_layout);
	if (r == VK_SUCCESS)
		r = ctx->fn.vkCreatePipelineLayout(ctx->device, &layout, NULL, &c->layout);
	return r;
}

// make_pipeline creates the compute pipeline at entry "main".
static VkResult make_pipeline(struct gh_vk *ctx, struct gh_compute *c)
{
	VkComputePipelineCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
		.stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
			  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = c->module, .pName = "main"},
		.layout = c->layout,
	};

	return ctx->fn.vkCreateComputePipelines(ctx->device, VK_NULL_HANDLE, 1, &info, NULL, &c->pipeline);
}

// make_set allocates the descriptor set and points its bindings at buffers.
static VkResult make_set(struct gh_vk *ctx, const struct gh_buffer *const *buffers, uint32_t n,
			 struct gh_compute *c)
{
	VkDescriptorPoolSize size = {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = n};
	VkDescriptorPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
					   .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &size};
	VkDescriptorSetAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
					     .descriptorSetCount = 1, .pSetLayouts = &c->set_layout};
	VkDescriptorBufferInfo info[GH_MAX_STORAGE_BUFFERS];
	VkWriteDescriptorSet write[GH_MAX_STORAGE_BUFFERS];
	VkResult r = ctx->fn.vkCreateDescriptorPool(ctx->device, &pool, NULL, &c->pool);

	alloc.descriptorPool = c->pool;
	if (r == VK_SUCCESS)
		r = ctx->fn.vkAllocateDescriptorSets(ctx->device, &alloc, &c->set);
	for (uint32_t i = 0; r == VK_SUCCESS && i < n; i++) {
		info[i] = (VkDescriptorBufferInfo){.buffer = buffers[i]->buffer, .range = VK_WHOLE_SIZE};
		write[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.dstSet = c->set, .dstBinding = i, .descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &info[i]};
	}
	if (r == VK_SUCCESS)
		ctx->fn.vkUpdateDescriptorSets(ctx->device, n, write, 0, NULL);
	return r;
}

VkResult gh_compute_create(struct gh_vk *ctx, const uint32_t *spv, size_t spv_size,
			   uint32_t push_size, const struct gh_buffer *const *buffers,
			   uint32_t n_buffers, struct gh_compute *out)
{
	VkResult r;

	memset(out, 0, sizeof *out);
	if (n_buffers == 0 || n_buffers > GH_MAX_STORAGE_BUFFERS)
		return VK_ERROR_INITIALIZATION_FAILED;
	out->push_size = push_size;
	r = make_module(ctx, spv, spv_size, out);
	if (r == VK_SUCCESS)
		r = make_layouts(ctx, n_buffers, out);
	if (r == VK_SUCCESS)
		r = make_pipeline(ctx, out);
	if (r == VK_SUCCESS)
		r = make_set(ctx, buffers, n_buffers, out);
	if (r != VK_SUCCESS)
		gh_compute_destroy(ctx, out);
	return r;
}

void gh_compute_destroy(struct gh_vk *ctx, struct gh_compute *c)
{
	if (c->pool)
		ctx->fn.vkDestroyDescriptorPool(ctx->device, c->pool, NULL);
	if (c->pipeline)
		ctx->fn.vkDestroyPipeline(ctx->device, c->pipeline, NULL);
	if (c->layout)
		ctx->fn.vkDestroyPipelineLayout(ctx->device, c->layout, NULL);
	if (c->set_layout)
		ctx->fn.vkDestroyDescriptorSetLayout(ctx->device, c->set_layout, NULL);
	if (c->module)
		ctx->fn.vkDestroyShaderModule(ctx->device, c->module, NULL);
	memset(c, 0, sizeof *c);
}

void gh_compute_record(struct gh_vk *ctx, VkCommandBuffer cmd, const struct gh_compute *c,
		       const void *push, uint32_t groups_x, uint32_t groups_y)
{
	ctx->fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c->pipeline);
	ctx->fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, c->layout, 0, 1, &c->set,
					0, NULL);
	if (c->push_size && push)
		ctx->fn.vkCmdPushConstants(cmd, c->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, c->push_size, push);
	ctx->fn.vkCmdDispatch(cmd, groups_x, groups_y, 1);
}
