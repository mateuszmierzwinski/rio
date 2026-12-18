// SPDX-License-Identifier: MIT
//
// Graphics pipelines for the GPU test ladder (harness.h gh_graphics_*):
// shaders that build their own vertices, a fixed viewport, optional blending.
#include <string.h>

#include "harness.h"

// make_shader wraps SPIR-V in a module.
static VkResult make_shader(struct gh_vk *ctx, const uint32_t *spv, size_t size, VkShaderModule *out)
{
	VkShaderModuleCreateInfo info = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
					 .codeSize = size, .pCode = spv};

	return ctx->fn.vkCreateShaderModule(ctx->device, &info, NULL, out);
}

// make_layout is the pipeline layout: set 0 when the spec has one.
static VkResult make_layout(struct gh_vk *ctx, const struct gh_graphics_spec *spec, struct gh_graphics *g)
{
	VkPipelineLayoutCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};

	if (spec->set_layout != VK_NULL_HANDLE) {
		info.setLayoutCount = 1;
		info.pSetLayouts = &spec->set_layout;
	}
	return ctx->fn.vkCreatePipelineLayout(ctx->device, &info, NULL, &g->layout);
}

// gh_fixed is the fixed-function state of a ladder pipeline, kept together so
// the create call reads as one statement.
struct gh_fixed {
	VkPipelineVertexInputStateCreateInfo vertex;
	VkPipelineInputAssemblyStateCreateInfo assembly;
	VkViewport viewport;
	VkRect2D scissor;
	VkPipelineViewportStateCreateInfo view;
	VkPipelineRasterizationStateCreateInfo raster;
	VkPipelineMultisampleStateCreateInfo samples;
	VkPipelineColorBlendAttachmentState blend_attachment;
	VkPipelineColorBlendStateCreateInfo blend;
};

// fixed_state fills f for a target of w x h; blend turns on source-alpha over.
static void fixed_state(struct gh_fixed *f, uint32_t w, uint32_t h, int blend)
{
	memset(f, 0, sizeof *f);
	f->vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	f->assembly = (VkPipelineInputAssemblyStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
	f->viewport = (VkViewport){0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f};
	f->scissor = (VkRect2D){{0, 0}, {w, h}};
	f->view = (VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.viewportCount = 1, .pViewports = &f->viewport, .scissorCount = 1, .pScissors = &f->scissor};
	f->raster = (VkPipelineRasterizationStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f};
	f->samples = (VkPipelineMultisampleStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
	f->blend_attachment = (VkPipelineColorBlendAttachmentState){.blendEnable = blend ? VK_TRUE : VK_FALSE,
		.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
		.colorBlendOp = VK_BLEND_OP_ADD, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
		.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .alphaBlendOp = VK_BLEND_OP_ADD,
		.colorWriteMask = 0xf};
	f->blend = (VkPipelineColorBlendStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1, .pAttachments = &f->blend_attachment};
}

// make_pipeline creates the pipeline from the two modules and the fixed state.
static VkResult make_pipeline(struct gh_vk *ctx, const struct gh_target *t, int blend, struct gh_graphics *g)
{
	struct gh_fixed f;
	VkPipelineShaderStageCreateInfo stages[2] = {
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
		 .module = g->vert, .pName = "main"},
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
		 .module = g->frag, .pName = "main"},
	};
	VkGraphicsPipelineCreateInfo info = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
		.stageCount = 2, .pStages = stages, .layout = g->layout, .renderPass = t->pass};

	fixed_state(&f, t->width, t->height, blend);
	info.pVertexInputState = &f.vertex;
	info.pInputAssemblyState = &f.assembly;
	info.pViewportState = &f.view;
	info.pRasterizationState = &f.raster;
	info.pMultisampleState = &f.samples;
	info.pColorBlendState = &f.blend;
	return ctx->fn.vkCreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &info, NULL, &g->pipeline);
}

VkResult gh_graphics_create(struct gh_vk *ctx, const struct gh_target *t,
			    const struct gh_graphics_spec *spec, struct gh_graphics *out)
{
	VkResult r;

	memset(out, 0, sizeof *out);
	r = make_shader(ctx, spec->vert_spv, spec->vert_size, &out->vert);
	if (r == VK_SUCCESS)
		r = make_shader(ctx, spec->frag_spv, spec->frag_size, &out->frag);
	if (r == VK_SUCCESS)
		r = make_layout(ctx, spec, out);
	if (r == VK_SUCCESS)
		r = make_pipeline(ctx, t, spec->blend, out);
	if (r != VK_SUCCESS)
		gh_graphics_destroy(ctx, out);
	return r;
}

void gh_graphics_destroy(struct gh_vk *ctx, struct gh_graphics *g)
{
	if (g->pipeline)
		ctx->fn.vkDestroyPipeline(ctx->device, g->pipeline, NULL);
	if (g->layout)
		ctx->fn.vkDestroyPipelineLayout(ctx->device, g->layout, NULL);
	if (g->frag)
		ctx->fn.vkDestroyShaderModule(ctx->device, g->frag, NULL);
	if (g->vert)
		ctx->fn.vkDestroyShaderModule(ctx->device, g->vert, NULL);
	memset(g, 0, sizeof *g);
}
