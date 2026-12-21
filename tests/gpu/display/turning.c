// SPDX-License-Identifier: MIT
//
// E2.2: T5's triangle turning on the display through Mesa's VK_KHR_display:
// the display and its mode from the driver, a display-plane surface, a FIFO
// swapchain, one picture a vsync. The swapchain's images are what the display
// shows — Mesa's PowerVR winsys allocates them as the display card's dumb
// buffers — so nothing is copied. Runs for the seconds given (default 10) and
// prints how many pictures were presented, their rate, and the slowest second.
//
//   turning [-offscreen] [-rerecord] [seconds] [images, 2 to 4: the swapchain's, default 3]
//
// Each image's command buffer is recorded once; the angle goes into the
// image's uniform buffer. -rerecord records it again every picture instead,
// as a program that changes what it draws does: Mesa then makes and frees GPU
// buffers each picture, which is what that costs the kernel.
//
// -offscreen draws the same pictures (1280x720) into images of its own, with
// no display: what a picture costs the CPU and the GPU, on any kernel — the
// Linux oracle's vkms is no display Mesa's PowerVR driver takes.
#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>

#include "harness.h"
#include "tests/gpu/shaders/triangle_frag.h"
#include "tests/gpu/shaders/turning_vert.h"

#define MAX_IMAGES 4u
#define MAX_MODES 8u
#define TURNS_PER_SECOND 0.25

// khr is every entry point the harness does not load.
struct khr {
	PFN_vkGetPhysicalDeviceDisplayPropertiesKHR displays;
	PFN_vkGetDisplayModePropertiesKHR modes;
	PFN_vkGetPhysicalDeviceDisplayPlanePropertiesKHR planes;
	PFN_vkGetDisplayPlaneSupportedDisplaysKHR plane_displays;
	PFN_vkCreateDisplayPlaneSurfaceKHR create_surface;
	PFN_vkDestroySurfaceKHR destroy_surface;
	PFN_vkGetPhysicalDeviceSurfaceSupportKHR surface_support;
	PFN_vkGetPhysicalDeviceSurfaceFormatsKHR surface_formats;
	PFN_vkCreateSwapchainKHR create_swapchain;
	PFN_vkGetSwapchainImagesKHR swapchain_images;
	PFN_vkAcquireNextImageKHR acquire;
	PFN_vkQueuePresentKHR present;
	PFN_vkCreateSemaphore create_semaphore;
	PFN_vkResetFences reset_fences;
};

// app is the whole program's state.
struct app {
	struct gh_vk vk;
	struct khr k;
	VkDisplayKHR display;
	VkDisplayModePropertiesKHR modes[MAX_MODES], mode;
	uint32_t nmodes;
	VkSurfaceKHR surface;
	VkSurfaceFormatKHR format;
	VkSwapchainKHR swapchain;
	uint32_t nimages, want_images;
	int offscreen, rerecord;
	struct gh_buffer turn[MAX_IMAGES]; /* each image's angle and aspect */
	VkDescriptorSetLayout set_layout;
	VkDescriptorPool sets_pool;
	VkDescriptorSet sets[MAX_IMAGES];
	struct gh_image own[MAX_IMAGES]; /* -offscreen's images */
	VkImage images[MAX_IMAGES];
	VkImageView views[MAX_IMAGES];
	VkFramebuffer framebuffers[MAX_IMAGES];
	VkRenderPass pass;
	VkPipelineLayout layout;
	VkPipeline pipeline;
	VkCommandPool pool;
	VkCommandBuffer cmds[MAX_IMAGES];
	VkFence fences[MAX_IMAGES];
	VkSemaphore acquired[MAX_IMAGES], rendered[MAX_IMAGES];
	double spent[4]; /* seconds in: the fence, acquire, record + submit, present */
};

static int fail(const char *what, VkResult r)
{
	printf("turning: FAIL %s: %s\n", what, gh_vk_result_name(r));
	return 1;
}

static double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

#define INSTANCE_FN(a, name) (void *)a->vk.fn.vkGetInstanceProcAddr(a->vk.instance, name)
#define DEVICE_FN(a, name) (void *)a->vk.fn.vkGetDeviceProcAddr(a->vk.device, name)

static int load_khr(struct app *a)
{
	struct khr *k = &a->k;
	k->displays = INSTANCE_FN(a, "vkGetPhysicalDeviceDisplayPropertiesKHR");
	k->modes = INSTANCE_FN(a, "vkGetDisplayModePropertiesKHR");
	k->planes = INSTANCE_FN(a, "vkGetPhysicalDeviceDisplayPlanePropertiesKHR");
	k->plane_displays = INSTANCE_FN(a, "vkGetDisplayPlaneSupportedDisplaysKHR");
	k->create_surface = INSTANCE_FN(a, "vkCreateDisplayPlaneSurfaceKHR");
	k->destroy_surface = INSTANCE_FN(a, "vkDestroySurfaceKHR");
	k->surface_support = INSTANCE_FN(a, "vkGetPhysicalDeviceSurfaceSupportKHR");
	k->surface_formats = INSTANCE_FN(a, "vkGetPhysicalDeviceSurfaceFormatsKHR");
	k->create_swapchain = DEVICE_FN(a, "vkCreateSwapchainKHR");
	k->swapchain_images = DEVICE_FN(a, "vkGetSwapchainImagesKHR");
	k->acquire = DEVICE_FN(a, "vkAcquireNextImageKHR");
	k->present = DEVICE_FN(a, "vkQueuePresentKHR");
	k->create_semaphore = DEVICE_FN(a, "vkCreateSemaphore");
	k->reset_fences = DEVICE_FN(a, "vkResetFences");
	return k->displays && k->modes && k->planes && k->plane_displays && k->create_surface && k->destroy_surface &&
			       k->surface_support && k->surface_formats && k->create_swapchain &&
			       k->swapchain_images && k->acquire && k->present && k->create_semaphore &&
			       k->reset_fences
		       ? 0
		       : -1;
}

static VkResult open_vulkan(struct app *a)
{
	static const char *const instance_ext[] = {"VK_KHR_surface", "VK_KHR_display"};
	static const char *const device_ext[] = {"VK_KHR_swapchain"};
	struct gh_vk_options opts = {.application = "turning", .need_graphics = 1,
				     .instance_extensions = instance_ext, .instance_extension_count = 2,
				     .device_extensions = device_ext, .device_extension_count = 1};
	gh_vk_options_from_env(&opts);
	VkResult r = gh_vk_open(&a->vk, &opts, stderr);
	return r != VK_SUCCESS ? r : load_khr(a) == 0 ? VK_SUCCESS : VK_ERROR_EXTENSION_NOT_PRESENT;
}

// find_display takes the first display and lists its modes (the preferred one first).
static VkResult find_display(struct app *a)
{
	VkDisplayPropertiesKHR d;
	uint32_t n = 1;
	VkResult r = a->k.displays(a->vk.physical, &n, &d);
	if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0)
		return n == 0 ? VK_ERROR_INITIALIZATION_FAILED : r;
	a->display = d.display;
	printf("turning: display \"%s\" %ux%u\n", d.displayName ? d.displayName : "", d.physicalResolution.width,
	       d.physicalResolution.height);
	a->nmodes = MAX_MODES;
	r = a->k.modes(a->vk.physical, d.display, &a->nmodes, a->modes);
	if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || a->nmodes == 0)
		return a->nmodes == 0 ? VK_ERROR_INITIALIZATION_FAILED : r;
	return VK_SUCCESS;
}

// make_surface puts a surface on plane 0 for a->mode.
static VkResult make_surface(struct app *a)
{
	VkDisplaySurfaceCreateInfoKHR info = {.sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
					      .displayMode = a->mode.displayMode,
					      .planeIndex = 0,
					      .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
					      .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
					      .imageExtent = a->mode.parameters.visibleRegion};
	VkBool32 ok = VK_FALSE;
	VkResult r = a->k.create_surface(a->vk.instance, &info, NULL, &a->surface);
	if (r != VK_SUCCESS)
		return r;
	r = a->k.surface_support(a->vk.physical, a->vk.queue_family, a->surface, &ok);
	return r != VK_SUCCESS ? r : ok ? VK_SUCCESS : VK_ERROR_FEATURE_NOT_PRESENT;
}

// pick_format takes B8G8R8A8_UNORM (XRGB8888 in memory) when offered, else
// the first; the format and its colour space go together, as offered.
static VkResult pick_format(struct app *a)
{
	VkSurfaceFormatKHR formats[16];
	uint32_t n = 16;
	VkResult r = a->k.surface_formats(a->vk.physical, a->surface, &n, formats);
	if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0)
		return n == 0 ? VK_ERROR_FORMAT_NOT_SUPPORTED : r;
	a->format = formats[0];
	for (uint32_t i = 0; i < n; i++) {
		printf("turning: surface format %d colour space %d\n", formats[i].format, formats[i].colorSpace);
		if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM)
			a->format = formats[i];
	}
	return VK_SUCCESS;
}

// make_swapchain: the images asked for (or more), FIFO (one picture a vsync), in the
// format pick_format chose — which setup() has called before this.
static VkResult make_swapchain(struct app *a)
{
	VkExtent2D extent = a->mode.parameters.visibleRegion;
	VkSwapchainCreateInfoKHR info = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
					 .surface = a->surface,
					 .minImageCount = a->want_images,
					 .imageFormat = a->format.format,
					 .imageColorSpace = a->format.colorSpace,
					 .imageExtent = extent,
					 .imageArrayLayers = 1,
					 .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
					 .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
					 .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
					 .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
					 .presentMode = VK_PRESENT_MODE_FIFO_KHR,
					 .clipped = VK_TRUE};
	VkResult r = a->k.create_swapchain(a->vk.device, &info, NULL, &a->swapchain);
	if (r != VK_SUCCESS)
		return r;
	a->nimages = MAX_IMAGES;
	r = a->k.swapchain_images(a->vk.device, a->swapchain, &a->nimages, a->images);
	printf("turning: swapchain of %u images, format %d\n", a->nimages, a->format.format);
	return r == VK_INCOMPLETE ? VK_SUCCESS : r;
}

static VkResult make_pass(struct app *a)
{
	VkAttachmentDescription colour = {.format = a->format.format,
					  .samples = VK_SAMPLE_COUNT_1_BIT,
					  .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
					  .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
					  .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
					  .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
					  .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
					  .finalLayout = a->offscreen ? VK_IMAGE_LAYOUT_GENERAL
								      : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
	VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
	VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
				    .colorAttachmentCount = 1,
				    .pColorAttachments = &ref};
	VkRenderPassCreateInfo info = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
				       .attachmentCount = 1,
				       .pAttachments = &colour,
				       .subpassCount = 1,
				       .pSubpasses = &sub};
	return a->vk.fn.vkCreateRenderPass(a->vk.device, &info, NULL, &a->pass);
}

// make_targets: a view and a framebuffer for each swapchain image.
static VkResult make_targets(struct app *a)
{
	VkExtent2D e = a->mode.parameters.visibleRegion;
	VkResult r = VK_SUCCESS;
	for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
		VkImageViewCreateInfo view = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
					      .image = a->images[i],
					      .viewType = VK_IMAGE_VIEW_TYPE_2D,
					      .format = a->format.format,
					      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
		r = a->vk.fn.vkCreateImageView(a->vk.device, &view, NULL, &a->views[i]);
		VkFramebufferCreateInfo fb = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
					      .renderPass = a->pass,
					      .attachmentCount = 1,
					      .pAttachments = &a->views[i],
					      .width = e.width,
					      .height = e.height,
					      .layers = 1};
		r = r != VK_SUCCESS ? r : a->vk.fn.vkCreateFramebuffer(a->vk.device, &fb, NULL, &a->framebuffers[i]);
	}
	return r;
}

static VkShaderModule module(struct app *a, const uint32_t *code, size_t size)
{
	VkShaderModuleCreateInfo info = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
					 .codeSize = size,
					 .pCode = code};
	VkShaderModule m = VK_NULL_HANDLE;
	(void)a->vk.fn.vkCreateShaderModule(a->vk.device, &info, NULL, &m);
	return m;
}

// make_layout: one uniform buffer (set 0, binding 0) for the vertex shader.
static VkResult make_layout(struct app *a)
{
	VkDescriptorSetLayoutBinding binding = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT,
						NULL};
	VkDescriptorSetLayoutCreateInfo set = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
					       .bindingCount = 1,
					       .pBindings = &binding};
	VkPipelineLayoutCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
					   .setLayoutCount = 1,
					   .pSetLayouts = &a->set_layout};
	VkResult r = a->vk.fn.vkCreateDescriptorSetLayout(a->vk.device, &set, NULL, &a->set_layout);
	return r != VK_SUCCESS ? r : a->vk.fn.vkCreatePipelineLayout(a->vk.device, &info, NULL, &a->layout);
}

// point_set_at: image i's descriptor set names image i's uniform buffer.
static void point_set_at(struct app *a, uint32_t i)
{
	VkDescriptorBufferInfo buffer = {a->turn[i].buffer, 0, VK_WHOLE_SIZE};
	VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
				      .dstSet = a->sets[i],
				      .descriptorCount = 1,
				      .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
				      .pBufferInfo = &buffer};
	a->vk.fn.vkUpdateDescriptorSets(a->vk.device, 1, &write, 0, NULL);
}

// make_uniforms: a uniform buffer and a descriptor set for each image.
static VkResult make_uniforms(struct app *a)
{
	VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, a->nimages};
	VkDescriptorPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
					   .maxSets = a->nimages,
					   .poolSizeCount = 1,
					   .pPoolSizes = &size};
	VkDescriptorSetLayout layouts[MAX_IMAGES];
	VkDescriptorSetAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
					     .descriptorSetCount = a->nimages,
					     .pSetLayouts = layouts};
	VkResult r = a->vk.fn.vkCreateDescriptorPool(a->vk.device, &pool, NULL, &a->sets_pool);
	for (uint32_t i = 0; i < a->nimages; i++)
		layouts[i] = a->set_layout;
	alloc.descriptorPool = a->sets_pool;
	r = r != VK_SUCCESS ? r : a->vk.fn.vkAllocateDescriptorSets(a->vk.device, &alloc, a->sets);
	for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
		r = gh_buffer_create(&a->vk, 4 * sizeof(float), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &a->turn[i]);
		if (r == VK_SUCCESS)
			point_set_at(a, i);
	}
	return r;
}

// set_angle: image i's angle and aspect, for the GPU's next reading.
static void set_angle(struct app *a, uint32_t i, float angle)
{
	VkExtent2D e = a->mode.parameters.visibleRegion;
	float turn[2] = {angle, (float)e.height / (float)e.width};
	memcpy(a->turn[i].map, turn, sizeof turn);
	gh_buffer_flush(&a->vk, &a->turn[i]);
}

// fixed is the pipeline's state that does not depend on the shaders.
struct fixed {
	VkPipelineVertexInputStateCreateInfo input;
	VkPipelineInputAssemblyStateCreateInfo assembly;
	VkViewport vp;
	VkRect2D sc;
	VkPipelineViewportStateCreateInfo viewport;
	VkPipelineRasterizationStateCreateInfo raster;
	VkPipelineMultisampleStateCreateInfo ms;
	VkPipelineColorBlendAttachmentState blend;
	VkPipelineColorBlendStateCreateInfo cb;
};

// fixed_state: triangles, the viewport the mode, no culling, no blending.
static void fixed_state(struct fixed *f, VkExtent2D e)
{
	memset(f, 0, sizeof *f);
	f->input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	f->assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	f->assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	f->vp = (VkViewport){0, 0, (float)e.width, (float)e.height, 0, 1};
	f->sc = (VkRect2D){{0, 0}, e};
	f->viewport = (VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
							  .viewportCount = 1, .pViewports = &f->vp,
							  .scissorCount = 1, .pScissors = &f->sc};
	f->raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	f->raster.polygonMode = VK_POLYGON_MODE_FILL;
	f->raster.cullMode = VK_CULL_MODE_NONE;
	f->raster.lineWidth = 1.0f;
	f->ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	f->ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	f->blend.colorWriteMask = 0xf;
	f->cb = (VkPipelineColorBlendStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
						      .attachmentCount = 1, .pAttachments = &f->blend};
}

// make_pipeline: turning.vert and T5's fragment shader over the fixed state.
static VkResult make_pipeline(struct app *a)
{
	struct fixed f;
	VkPipelineShaderStageCreateInfo stages[2] = {
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
		 .module = module(a, turning_vert_spv, turning_vert_spv_size), .pName = "main"},
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
		 .module = module(a, triangle_frag_spv, triangle_frag_spv_size), .pName = "main"}};
	fixed_state(&f, a->mode.parameters.visibleRegion);
	VkGraphicsPipelineCreateInfo info = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
					     .stageCount = 2, .pStages = stages, .pVertexInputState = &f.input,
					     .pInputAssemblyState = &f.assembly, .pViewportState = &f.viewport,
					     .pRasterizationState = &f.raster, .pMultisampleState = &f.ms,
					     .pColorBlendState = &f.cb, .layout = a->layout, .renderPass = a->pass};
	return a->vk.fn.vkCreateGraphicsPipelines(a->vk.device, VK_NULL_HANDLE, 1, &info, NULL, &a->pipeline);
}

// make_frames: a command buffer, a fence and two semaphores for each image.
static VkResult make_frames(struct app *a)
{
	VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
					.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
					.queueFamilyIndex = a->vk.queue_family};
	VkCommandBufferAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
					     .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
					     .commandBufferCount = a->nimages};
	VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
	VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
	VkResult r = a->vk.fn.vkCreateCommandPool(a->vk.device, &pool, NULL, &a->pool);
	alloc.commandPool = a->pool;
	r = r != VK_SUCCESS ? r : a->vk.fn.vkAllocateCommandBuffers(a->vk.device, &alloc, a->cmds);
	for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
		r = a->vk.fn.vkCreateFence(a->vk.device, &fence, NULL, &a->fences[i]);
		r = r != VK_SUCCESS ? r : a->k.create_semaphore(a->vk.device, &sem, NULL, &a->acquired[i]);
		r = r != VK_SUCCESS ? r : a->k.create_semaphore(a->vk.device, &sem, NULL, &a->rendered[i]);
	}
	return r;
}

// record draws the triangle into image i, at the angle its uniform buffer holds.
static VkResult record(struct app *a, uint32_t i)
{
	VkExtent2D e = a->mode.parameters.visibleRegion;
	VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	VkClearValue clear = {.color = {{0.05f, 0.05f, 0.1f, 1.0f}}};
	VkRenderPassBeginInfo pass = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
				      .renderPass = a->pass,
				      .framebuffer = a->framebuffers[i],
				      .renderArea = {{0, 0}, e},
				      .clearValueCount = 1,
				      .pClearValues = &clear};
	VkResult r = a->vk.fn.vkBeginCommandBuffer(a->cmds[i], &begin);
	a->vk.fn.vkCmdBeginRenderPass(a->cmds[i], &pass, VK_SUBPASS_CONTENTS_INLINE);
	a->vk.fn.vkCmdBindPipeline(a->cmds[i], VK_PIPELINE_BIND_POINT_GRAPHICS, a->pipeline);
	a->vk.fn.vkCmdBindDescriptorSets(a->cmds[i], VK_PIPELINE_BIND_POINT_GRAPHICS, a->layout, 0, 1, &a->sets[i], 0,
					 NULL);
	a->vk.fn.vkCmdDraw(a->cmds[i], 3, 1, 0, 0);
	a->vk.fn.vkCmdEndRenderPass(a->cmds[i]);
	return r != VK_SUCCESS ? r : a->vk.fn.vkEndCommandBuffer(a->cmds[i]);
}

// submit draws image `i` once `slot`'s acquire is done, signalling `slot`'s
// rendered semaphore and fence (-offscreen: the fence only).
static VkResult submit(struct app *a, uint32_t slot, uint32_t i)
{
	VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	uint32_t sems = a->offscreen ? 0u : 1u;
	VkSubmitInfo info = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = sems,
			     .pWaitSemaphores = &a->acquired[slot], .pWaitDstStageMask = &stage,
			     .commandBufferCount = 1, .pCommandBuffers = &a->cmds[i],
			     .signalSemaphoreCount = sems, .pSignalSemaphores = &a->rendered[slot]};
	return a->vk.fn.vkQueueSubmit(a->vk.queue, 1, &info, a->fences[slot]);
}

static VkResult present(struct app *a, uint32_t slot, uint32_t i)
{
	VkPresentInfoKHR info = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
				 .pWaitSemaphores = &a->rendered[slot], .swapchainCount = 1,
				 .pSwapchains = &a->swapchain, .pImageIndices = &i};
	return a->k.present(a->vk.queue, &info);
}

// frame: one picture — acquired, drawn, presented, the time of each step
// added to a->spent. `slot` rotates the
// semaphores and fences, so no frame waits on itself; the command buffer is
// the image's, which its fence's wait has freed.
static VkResult frame(struct app *a, uint32_t slot, float angle)
{
	uint32_t i = slot;
	double t0 = now_s(), t1, t2, t3;
	VkResult r = a->vk.fn.vkWaitForFences(a->vk.device, 1, &a->fences[slot], VK_TRUE, 1000000000ull);
	t1 = now_s();
	if (!a->offscreen)
		r = r != VK_SUCCESS ? r : a->k.acquire(a->vk.device, a->swapchain, 1000000000ull, a->acquired[slot],
						       VK_NULL_HANDLE, &i);
	t2 = now_s();
	r = r != VK_SUCCESS ? r : a->k.reset_fences(a->vk.device, 1, &a->fences[slot]);
	set_angle(a, i, angle);
	if (a->rerecord)
		r = r != VK_SUCCESS ? r : record(a, i);
	r = r != VK_SUCCESS ? r : submit(a, slot, i);
	t3 = now_s();
	if (!a->offscreen)
		r = r != VK_SUCCESS ? r : present(a, slot, i);
	a->spent[0] += t1 - t0, a->spent[1] += t2 - t1, a->spent[2] += t3 - t2, a->spent[3] += now_s() - t3;
	return r;
}

// try_mode: a surface, its format and a swapchain for mode i. A display that
// cannot run the mode refuses the swapchain (VK_ERROR_INITIALIZATION_FAILED,
// Mesa's test commit); the surface is then given back.
static VkResult try_mode(struct app *a, uint32_t i, const char **step)
{
	VkResult r;
	a->mode = a->modes[i];
	printf("turning: mode %ux%u at %u mHz\n", a->mode.parameters.visibleRegion.width,
	       a->mode.parameters.visibleRegion.height, a->mode.parameters.refreshRate);
	*step = "the display's surface", r = make_surface(a);
	if (r == VK_SUCCESS)
		*step = "the surface's formats", r = pick_format(a);
	if (r == VK_SUCCESS)
		*step = "the swapchain", r = make_swapchain(a);
	if (r != VK_SUCCESS && a->surface != VK_NULL_HANDLE) {
		a->k.destroy_surface(a->vk.instance, a->surface, NULL);
		a->surface = VK_NULL_HANDLE;
	}
	return r;
}

// own_images: -offscreen's images, 1280x720 B8G8R8A8_UNORM, in place of a swapchain.
static VkResult own_images(struct app *a)
{
	VkResult r = VK_SUCCESS;
	a->mode.parameters.visibleRegion = (VkExtent2D){1280u, 720u};
	a->format = (VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
	a->nimages = a->want_images;
	for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
		r = gh_image_create(&a->vk, 1280u, 720u, a->format.format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
				    &a->own[i]);
		a->images[i] = a->own[i].image;
	}
	return r;
}

// on_a_display: the display, and a swapchain on the first mode it takes.
static VkResult on_a_display(struct app *a, const char **step)
{
	VkResult r;
	*step = "the display", r = find_display(a);
	for (uint32_t i = 0; r == VK_SUCCESS && i < a->nmodes; i++) {
		r = try_mode(a, i, step);
		if (r == VK_ERROR_INITIALIZATION_FAILED && i + 1 < a->nmodes) {
			printf("turning: the display does not take this mode\n");
			r = VK_SUCCESS;
		} else {
			break;
		}
	}
	return r;
}

// setup: everything from the loader to the frames' semaphores.
static VkResult setup(struct app *a, const char **step)
{
	VkResult r = open_vulkan(a);
	*step = "opening Vulkan with VK_KHR_display";
	if (r == VK_SUCCESS && a->offscreen)
		*step = "the images", r = own_images(a);
	else if (r == VK_SUCCESS)
		r = on_a_display(a, step);
	if (r == VK_SUCCESS)
		*step = "the render pass", r = make_pass(a);
	if (r == VK_SUCCESS)
		*step = "the targets", r = make_targets(a);
	if (r == VK_SUCCESS)
		*step = "the pipeline", r = make_layout(a), r = r != VK_SUCCESS ? r : make_pipeline(a);
	if (r == VK_SUCCESS)
		*step = "the uniform buffers", r = make_uniforms(a);
	if (r == VK_SUCCESS)
		*step = "the frames", r = make_frames(a);
	for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++)
		*step = "recording", r = record(a, i);
	return r;
}

// rate is what the run measured: pictures, seconds, the slowest second.
struct rate {
	uint64_t frames;
	double seconds;
	uint32_t slowest; /* pictures in the slowest whole second */
};

static VkResult run(struct app *a, double seconds, struct rate *out)
{
	double start = now_s(), second = start, t = start;
	uint32_t in_second = 0;
	VkResult r = VK_SUCCESS;
	out->slowest = UINT32_MAX;
	for (out->frames = 0; r == VK_SUCCESS && t - start < seconds; out->frames++) {
		r = frame(a, (uint32_t)(out->frames % a->nimages), (float)(2.0 * M_PI * TURNS_PER_SECOND * (t - start)));
		t = now_s();
		in_second++;
		if (t - second >= 1.0) {
			out->slowest = in_second < out->slowest ? in_second : out->slowest;
			in_second = 0;
			second += 1.0;
		}
	}
	out->seconds = t - start;
	return r;
}

// parse_args reads [-offscreen] [-rerecord] [seconds] [images]; the seconds.
static double parse_args(struct app *a, int argc, char **argv)
{
	a->offscreen = argc > 1 && strcmp(argv[1], "-offscreen") == 0;
	argc -= a->offscreen, argv += a->offscreen;
	a->rerecord = argc > 1 && strcmp(argv[1], "-rerecord") == 0;
	argc -= a->rerecord, argv += a->rerecord;
	a->want_images = argc > 2 ? (uint32_t)atoi(argv[2]) : 3u;
	if (a->want_images < 2u || a->want_images > MAX_IMAGES)
		a->want_images = 3u;
	return argc > 1 ? atof(argv[1]) : 10.0;
}

static double ms_of(const struct timeval *tv)
{
	return (double)tv->tv_sec * 1e3 + (double)tv->tv_usec / 1e3;
}

// report prints the rate, a picture's time in each step, and its CPU time.
static void report(const struct app *a, const struct rate *rate, VkResult r)
{
	double n = (double)rate->frames;
	struct rusage use;
	printf("turning: %s: %llu pictures in %.1f s, %.2f a second, the slowest second %u\n",
	       r == VK_SUCCESS ? "done" : gh_vk_result_name(r), (unsigned long long)rate->frames, rate->seconds,
	       n / rate->seconds, rate->slowest);
	if (rate->frames == 0)
		return;
	printf("turning: a picture's ms: fence %.2f, acquire %.2f, record and submit %.2f, present %.2f\n",
	       1e3 * a->spent[0] / n, 1e3 * a->spent[1] / n, 1e3 * a->spent[2] / n, 1e3 * a->spent[3] / n);
	if (getrusage(RUSAGE_SELF, &use) == 0)
		printf("turning: a picture's CPU ms: user %.2f, system %.2f\n", ms_of(&use.ru_utime) / n,
		       ms_of(&use.ru_stime) / n);
}

int main(int argc, char **argv)
{
	static struct app a;
	struct rate rate = {0};
	const char *step = "";
	double seconds = parse_args(&a, argc, argv);
	VkResult r;
	setvbuf(stdout, NULL, _IOLBF, 0);
	if ((r = setup(&a, &step)) != VK_SUCCESS)
		return fail(step, r);
	r = run(&a, seconds, &rate);
	(void)a.vk.fn.vkDeviceWaitIdle(a.vk.device);
	report(&a, &rate, r);
	return r == VK_SUCCESS ? 0 : 1;
}
