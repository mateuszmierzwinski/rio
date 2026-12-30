#define _GNU_SOURCE
#include "accel_vk.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "harness.h"
#include "userland/ui/accel/accel_frag.h"
#include "userland/ui/accel/accel_glass_frag.h"
#include "userland/ui/accel/accel_glass_solid_frag.h"
#include "userland/ui/accel/accel_layer_frag.h"
#include "userland/ui/accel/accel_solid_frag.h"
#include "userland/ui/accel/accel_solid_picture_frag.h"
#include "userland/ui/accel/accel_vert.h"

#define IMAGES_MAX 4u
#define IMAGES_WANTED 3u
#define MODES_MAX 8u
#define WAIT_NS 1000000000ull

/* The entry points the harness does not load. */
struct more_fns {
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR displays;
    PFN_vkGetDisplayModePropertiesKHR modes;
    PFN_vkCreateDisplayPlaneSurfaceKHR create_surface;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR surface_support;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR surface_formats;
    PFN_vkCreateSwapchainKHR create_swapchain;
    PFN_vkGetSwapchainImagesKHR swapchain_images;
    PFN_vkAcquireNextImageKHR acquire;
    PFN_vkQueuePresentKHR present;
    PFN_vkCreateSemaphore create_semaphore;
    PFN_vkResetFences reset_fences;
    PFN_vkCmdSetScissor set_scissor;
    PFN_vkQueueWaitIdle wait_idle;
};

#define PIPELINES (ACCEL_PAINTS_SOLID_GLASS + 1)
#define UPLOADS_MAX 512u                       /* parts of pictures a frame may upload */
#define STAGING_BYTES (16u * 1024u * 1024u)    /* their pixels: four 720p screens */

struct accel {
    struct gh_vk vk;
    struct more_fns k;
    bool offscreen;
    bool onto;                /* drawn into memory imported from a descriptor (accel_open_onto): kept, never cleared */
    int onto_fd;
    int onto_fd_second;       /* a second such memory, drawn into at every other frame (accel_open_onto_two); -1: none */
    uint32_t onto_stride;
    VkRect2D area;            /* onto: the part the next frame draws in */
    bool covers;              /* onto: the next frame draws all of `area`: nothing to load */
    VkRenderPass pass_fresh;  /* onto: as `pass`, loading nothing */
    VkFramebuffer framebuffers_fresh[IMAGES_MAX];
    VkExtent2D extent;
    VkSurfaceKHR surface;
    VkSurfaceFormatKHR format;
    VkSwapchainKHR swapchain;
    uint32_t nimages;
    struct gh_image own[IMAGES_MAX]; /* offscreen's */
    VkImage images[IMAGES_MAX];
    VkImageView views[IMAGES_MAX];
    VkFramebuffer framebuffers[IMAGES_MAX];
    VkRenderPass pass;
    bool one_pass;            /* ACCEL_ONE_PASS: every quad blended in the list's order, as it was (the control) */
    VkImage depth;
    VkDeviceMemory depth_memory;
    VkImageView depth_view;
    VkDescriptorSetLayout picture_layout, quads_layout;
    VkDescriptorPool pool;
    VkPipelineLayout layout;
    VkPipeline pipelines[PIPELINES]; /* one a shader, by drawlist.h's accel_paints: the solid ones write depth and do not blend */
    VkCommandPool commands;
    /* per picture: its quads, its commands, and the fence of its last frame */
    struct gh_buffer quads[IMAGES_MAX];
    VkDescriptorSet quad_sets[IMAGES_MAX];
    VkCommandBuffer cmds[IMAGES_MAX];
    VkFence fences[IMAGES_MAX];
    VkSemaphore acquired[IMAGES_MAX], rendered[IMAGES_MAX];
    uint32_t slot; /* which pair of semaphores the next frame uses */
    uint32_t last; /* the picture the last frame drew into */
    struct gh_texture textures[ACCEL_TEXTURES_MAX];
    bool texture_used[ACCEL_TEXTURES_MAX];
    uint32_t ntextures;       /* one past the highest number ever handed out */
    struct gh_buffer staging; /* the pixels of the parts waiting to be uploaded, one after another */
    struct upload {
        uint32_t texture;
        struct gh_part part;
    } uploads[UPLOADS_MAX];   /* the parts the next frame's commands upload first */
    uint32_t nuploads;
    VkDeviceSize staged;      /* bytes of `staging` in use */
    struct gh_buffer readback; /* what accel_read copies the picture out through */
};

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static bool load_more(struct accel *a) {
    struct more_fns *k = &a->k;
    PFN_vkGetInstanceProcAddr inst = a->vk.fn.vkGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr dev = a->vk.fn.vkGetDeviceProcAddr;
    k->displays = (void *)inst(a->vk.instance, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    k->modes = (void *)inst(a->vk.instance, "vkGetDisplayModePropertiesKHR");
    k->create_surface = (void *)inst(a->vk.instance, "vkCreateDisplayPlaneSurfaceKHR");
    k->surface_support = (void *)inst(a->vk.instance, "vkGetPhysicalDeviceSurfaceSupportKHR");
    k->surface_formats = (void *)inst(a->vk.instance, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    k->create_swapchain = (void *)dev(a->vk.device, "vkCreateSwapchainKHR");
    k->swapchain_images = (void *)dev(a->vk.device, "vkGetSwapchainImagesKHR");
    k->acquire = (void *)dev(a->vk.device, "vkAcquireNextImageKHR");
    k->present = (void *)dev(a->vk.device, "vkQueuePresentKHR");
    k->create_semaphore = (void *)dev(a->vk.device, "vkCreateSemaphore");
    k->reset_fences = (void *)dev(a->vk.device, "vkResetFences");
    k->set_scissor = (void *)dev(a->vk.device, "vkCmdSetScissor");
    k->wait_idle = (void *)dev(a->vk.device, "vkQueueWaitIdle");
    return k->create_semaphore && k->reset_fences && k->set_scissor && k->wait_idle &&
           (a->offscreen || (k->displays && k->modes && k->create_surface && k->surface_support && k->surface_formats &&
                             k->create_swapchain && k->swapchain_images && k->acquire && k->present));
}

static VkResult open_vulkan(struct accel *a) {
    static const char *const instance_ext[] = {"VK_KHR_surface", "VK_KHR_display"};
    static const char *const device_ext[] = {"VK_KHR_swapchain"};
    static const char *const import_ext[] = {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf",
                                             "VK_KHR_image_format_list", "VK_EXT_image_drm_format_modifier"};
    struct gh_vk_options opts = {.application = "rio-accelerant", .need_graphics = 1};
    VkResult r;
    if (!a->offscreen) {
        opts.instance_extensions = instance_ext, opts.instance_extension_count = 2;
        opts.device_extensions = device_ext, opts.device_extension_count = 1;
    }
    if (a->onto) {
        opts.device_extensions = import_ext, opts.device_extension_count = 4;
    }
    /* **The display server asks for the usual priority, not a high one**
     * (2026-12-30). High put its jobs ahead of its clients' on the GPU (a
     * program that fills the GPU had held every frame of the desktop up: 30
     * a second, two in three late, under gears at 234), but a client's
     * geometry job that is set aside for a job of higher priority and taken
     * up again reads through a null address when it goes on: the firmware
     * ends it ("it hung the GPU", at GPU address 0xd0), the client's frame
     * is lost, and now and then the GPU stands still until the firmware's
     * deadline. Measured with one frame of a game replayed in a window:
     * about 27 such faults in 2,000 frames with high, none in 8,000 with
     * the usual; none either with the desktop stopped, or with two clients
     * of equal priority at once. Until taking a job up again is right
     * (the context's stored state, in the kernel's driver or in Mesa's),
     * a late desktop frame under a client that fills the GPU is the lesser
     * harm. ACCEL_HIGH_PRIORITY=1 asks for high again, to work on it. */
    opts.high_priority = getenv("ACCEL_HIGH_PRIORITY") != NULL;
    gh_vk_options_from_env(&opts);
    r = gh_vk_open(&a->vk, &opts, stderr);
    return r != VK_SUCCESS ? r : load_more(a) ? VK_SUCCESS : VK_ERROR_EXTENSION_NOT_PRESENT;
}

/* ── the pictures drawn into ───────────────────────────────────────────── */

/* A surface on the display's plane 0 for `mode`, its format (B8G8R8A8 when
 * offered) and a swapchain of the card's buffers, one picture a vsync. */
static VkResult swapchain_for(struct accel *a, const VkDisplayModePropertiesKHR *mode) {
    VkDisplaySurfaceCreateInfoKHR surface = {.sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
                                             .displayMode = mode->displayMode,
                                             .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
                                             .alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR,
                                             .imageExtent = mode->parameters.visibleRegion};
    VkSurfaceFormatKHR formats[16];
    uint32_t n = 16;
    VkBool32 ok = VK_FALSE;
    VkResult r = a->k.create_surface(a->vk.instance, &surface, NULL, &a->surface);
    r = r != VK_SUCCESS ? r : a->k.surface_support(a->vk.physical, a->vk.queue_family, a->surface, &ok);
    r = r != VK_SUCCESS ? r : a->k.surface_formats(a->vk.physical, a->surface, &n, formats);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0 || !ok) {
        return r != VK_SUCCESS && r != VK_INCOMPLETE ? r : VK_ERROR_FORMAT_NOT_SUPPORTED;
    }
    a->format = formats[0];
    for (uint32_t i = 0; i < n; i++) {
        a->format = formats[i].format == VK_FORMAT_B8G8R8A8_UNORM ? formats[i] : a->format;
    }
    a->extent = mode->parameters.visibleRegion;
    return a->k.create_swapchain(a->vk.device,
                                 &(VkSwapchainCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                                                             .surface = a->surface,
                                                             .minImageCount = IMAGES_WANTED,
                                                             .imageFormat = a->format.format,
                                                             .imageColorSpace = a->format.colorSpace,
                                                             .imageExtent = a->extent,
                                                             .imageArrayLayers = 1,
                                                             .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                                             .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
                                                             .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                                                             .presentMode = VK_PRESENT_MODE_FIFO_KHR,
                                                             .clipped = VK_TRUE},
                                 NULL, &a->swapchain);
}

/* The first display, and the first of its modes the card takes. */
static VkResult on_the_display(struct accel *a) {
    VkDisplayPropertiesKHR display;
    VkDisplayModePropertiesKHR modes[MODES_MAX];
    uint32_t one = 1, nmodes = MODES_MAX;
    VkResult r = a->k.displays(a->vk.physical, &one, &display);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || one == 0) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    r = a->k.modes(a->vk.physical, display.display, &nmodes, modes);
    r = r == VK_INCOMPLETE ? VK_SUCCESS : r;
    for (uint32_t i = 0; r == VK_SUCCESS && i < nmodes; i++) {
        r = swapchain_for(a, &modes[i]);
        if (r != VK_ERROR_INITIALIZATION_FAILED || i + 1u == nmodes) {
            break; /* taken, or refused for another reason than "not this mode" */
        }
        r = VK_SUCCESS;
    }
    a->nimages = IMAGES_MAX;
    r = r != VK_SUCCESS ? r : a->k.swapchain_images(a->vk.device, a->swapchain, &a->nimages, a->images);
    return r == VK_INCOMPLETE ? VK_SUCCESS : r;
}

static VkResult own_pictures(struct accel *a, uint32_t width, uint32_t height) {
    VkResult r = VK_SUCCESS;
    a->extent = (VkExtent2D){width, height};
    a->format = (VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    a->nimages = IMAGES_WANTED;
    for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
        r = gh_image_create(&a->vk, width, height, a->format.format,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &a->own[i]);
        a->images[i] = a->own[i].image;
    }
    return r;
}

/* The layout the render pass finds and leaves it in. What the memory holds
 * stays: this driver's layouts are book-keeping, and the first frame's load
 * is the proof (acceldemo -onto). */
static void settle_onto(struct gh_vk *vk, VkCommandBuffer cmd, void *user) {
    struct accel *a = user;
    for (uint32_t i = 0; i < a->nimages; i++) {
        VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                  .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,
                                  .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                  .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = a->images[i],
                                  .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vk->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                    0, 0, NULL, 0, NULL, 1, &b);
    }
}

/* The picture of a renderer opened onto somebody's memory: an image whose pixels are that memory; two
 * of them when it was given two (frames then go into them in turn, the first into the first). */
static VkResult picture_onto(struct accel *a, uint32_t width, uint32_t height) {
    struct gh_layout at = {width, height, 0, a->onto_stride};
    VkResult r;
    a->extent = (VkExtent2D){width, height};
    a->area = (VkRect2D){{0, 0}, a->extent};
    a->format = (VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    a->nimages = 1;
    r = gh_image_import(&a->vk, a->onto_fd, &at, a->format.format,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &a->own[0]);
    a->images[0] = a->own[0].image;
    if (r == VK_SUCCESS && a->onto_fd_second >= 0) {
        r = gh_image_import(&a->vk, a->onto_fd_second, &at, a->format.format,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &a->own[1]);
        a->images[1] = a->own[1].image;
        a->nimages = 2;
    }
    return r != VK_SUCCESS ? r : gh_submit_once(&a->vk, settle_onto, a, 5000u);
}

/* The depth picture: it lives in the GPU's tile memory while a frame is
 * drawn and is never kept (cleared at the start, not stored at the end). */
static VkResult make_depth(struct accel *a) {
    VkImageCreateInfo info = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                              .format = VK_FORMAT_D32_SFLOAT, .extent = {a->extent.width, a->extent.height, 1},
                              .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                              .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT};
    VkImageViewCreateInfo view = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                  .format = VK_FORMAT_D32_SFLOAT,
                                  .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
    VkMemoryRequirements need;
    VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkResult r = a->vk.fn.vkCreateImage(a->vk.device, &info, NULL, &a->depth);
    if (r != VK_SUCCESS) {
        return r;
    }
    a->vk.fn.vkGetImageMemoryRequirements(a->vk.device, a->depth, &need);
    alloc.allocationSize = need.size;
    alloc.memoryTypeIndex = (uint32_t)gh_find_memory_type(&a->vk.memory, need.memoryTypeBits, 0);
    r = a->vk.fn.vkAllocateMemory(a->vk.device, &alloc, NULL, &a->depth_memory);
    r = r != VK_SUCCESS ? r : a->vk.fn.vkBindImageMemory(a->vk.device, a->depth, a->depth_memory, 0);
    view.image = a->depth;
    return r != VK_SUCCESS ? r : a->vk.fn.vkCreateImageView(a->vk.device, &view, NULL, &a->depth_view);
}

static VkResult make_pass_as(struct accel *a, bool load, VkRenderPass *out) {
    VkAttachmentDescription depth = {.format = VK_FORMAT_D32_SFLOAT, .samples = VK_SAMPLE_COUNT_1_BIT,
                                     .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                     .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                     .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                     .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depth_ref = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentDescription both[2];
    VkAttachmentDescription colour = {.format = a->format.format,
                                      .samples = VK_SAMPLE_COUNT_1_BIT,
                                      .loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD
                                                : a->onto ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_CLEAR,
                                      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                      .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                      .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                      .initialLayout = a->onto ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
                                      .finalLayout = a->offscreen ? VK_IMAGE_LAYOUT_GENERAL
                                                                  : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1,
                                .pColorAttachments = &ref};
    VkRenderPassCreateInfo info = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                   .attachmentCount = 2u, .pAttachments = both, .subpassCount = 1,
                                   .pSubpasses = &sub};
    both[0] = colour, both[1] = depth;
    sub.pDepthStencilAttachment = &depth_ref;
    return a->vk.fn.vkCreateRenderPass(a->vk.device, &info, NULL, out);
}

/* The render pass; onto memory, one that loads what is there and one that does not. */
static VkResult make_pass(struct accel *a) {
    VkResult r = make_pass_as(a, a->onto, &a->pass);
    return r != VK_SUCCESS || !a->onto ? r : make_pass_as(a, false, &a->pass_fresh);
}

static VkResult make_targets(struct accel *a) {
    VkResult r = VK_SUCCESS;
    for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
        VkImageViewCreateInfo view = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = a->images[i],
                                      .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = a->format.format,
                                      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VkImageView both[2];
        VkFramebufferCreateInfo fb = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = a->pass,
                                      .attachmentCount = 2u, .pAttachments = both,
                                      .width = a->extent.width, .height = a->extent.height, .layers = 1};
        r = a->vk.fn.vkCreateImageView(a->vk.device, &view, NULL, &a->views[i]);
        both[0] = a->views[i], both[1] = a->depth_view;
        r = r != VK_SUCCESS ? r : a->vk.fn.vkCreateFramebuffer(a->vk.device, &fb, NULL, &a->framebuffers[i]);
        if (r == VK_SUCCESS && a->onto) {
            fb.renderPass = a->pass_fresh;
            r = a->vk.fn.vkCreateFramebuffer(a->vk.device, &fb, NULL, &a->framebuffers_fresh[i]);
        }
    }
    return r;
}

/* ── the pipeline ──────────────────────────────────────────────────────── */

static VkResult set_layout(struct accel *a, VkDescriptorType type, VkShaderStageFlags stage, VkDescriptorSetLayout *out) {
    VkDescriptorSetLayoutBinding bind = {.binding = 0, .descriptorCount = 1, .descriptorType = type, .stageFlags = stage};
    VkDescriptorSetLayoutCreateInfo info = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .bindingCount = 1, .pBindings = &bind};
    return a->vk.fn.vkCreateDescriptorSetLayout(a->vk.device, &info, NULL, out);
}

/* Set 0 is a picture for the fragment shader (as the harness's textures
 * are laid out), set 1 the frame's quads for the vertex shader, set 2 a
 * second picture, which only glass has. */
static VkResult make_layouts(struct accel *a) {
    VkPushConstantRange size = {VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(float)};
    VkDescriptorSetLayout sets[3];
    VkPipelineLayoutCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 3,
                                       .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &size};
    VkResult r = set_layout(a, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT,
                            &a->picture_layout);
    r = r != VK_SUCCESS ? r : set_layout(a, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_VERTEX_BIT,
                                         &a->quads_layout);
    sets[0] = a->picture_layout, sets[1] = a->quads_layout, sets[2] = a->picture_layout; /* 2: glass's shape */
    return r != VK_SUCCESS ? r : a->vk.fn.vkCreatePipelineLayout(a->vk.device, &info, NULL, &a->layout);
}

static VkShaderModule module(struct accel *a, const uint32_t *code, size_t size) {
    VkShaderModuleCreateInfo info = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size,
                                     .pCode = code};
    VkShaderModule m = VK_NULL_HANDLE;
    (void)a->vk.fn.vkCreateShaderModule(a->vk.device, &info, NULL, &m);
    return m;
}

/* Two triangles a quad from the vertex number, no vertex input; the clip is
 * the one thing set per draw; premultiplied colour over what is there.
 * `ACCEL_NO_BLEND` and `ACCEL_NO_COLOR` in the environment switch blending
 * and colour writes off: for measuring what each costs (README), not for use.
 * Runs to 30 lines: it is one description of one object, each line a field
 * the next structure points at (Rule 11, Single derivation). */
/* The fragment shader of each kind of paint. */
static VkShaderModule fragment_module(struct accel *a, enum accel_paints paints) {
    static const struct {
        const uint32_t *code;
        const size_t *size;
    } of[PIPELINES] = {[ACCEL_PAINTS_SHAPES] = {accel_frag_spv, &accel_frag_spv_size},
                       [ACCEL_PAINTS_LAYER] = {accel_layer_frag_spv, &accel_layer_frag_spv_size},
                       [ACCEL_PAINTS_GLASS] = {accel_glass_frag_spv, &accel_glass_frag_spv_size},
                       [ACCEL_PAINTS_SOLID] = {accel_solid_frag_spv, &accel_solid_frag_spv_size},
                       [ACCEL_PAINTS_SOLID_PICTURE] = {accel_solid_picture_frag_spv, &accel_solid_picture_frag_spv_size},
                       [ACCEL_PAINTS_SOLID_GLASS] = {accel_glass_solid_frag_spv, &accel_glass_solid_frag_spv_size}};
    return module(a, of[paints].code, *of[paints].size);
}

/* One of the pipelines: for solid quads (their own short shaders, no
 * blending, depth written) or for the rest (blended, depth only tested).
 * All test depth, which is the quad's place in the list. */
static VkResult make_pipeline(struct accel *a, enum accel_paints paints, VkPipeline *out) {
    bool solid = paints >= ACCEL_PAINTS_SOLID;
    VkPipelineShaderStageCreateInfo stages[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = module(a, accel_vert_spv, accel_vert_spv_size), .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = fragment_module(a, paints), .pName = "main"}};
    VkPipelineVertexInputStateCreateInfo input = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport vp = {0, 0, (float)a->extent.width, (float)a->extent.height, 0, 1};
    VkPipelineViewportStateCreateInfo viewport = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                                  .viewportCount = 1, .pViewports = &vp, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo raster = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                     .polygonMode = VK_POLYGON_MODE_FILL, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendAttachmentState over = {.blendEnable = !solid, .colorWriteMask = 0xf,
                                                .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                                                .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                                .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};
    VkPipelineColorBlendStateCreateInfo blend = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                                 .attachmentCount = 1, .pAttachments = &over};
    VkPipelineDepthStencilStateCreateInfo order = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                   .depthTestEnable = VK_TRUE, .depthWriteEnable = solid,
                                                   .depthCompareOp = VK_COMPARE_OP_LESS};
    VkDynamicState clip = VK_DYNAMIC_STATE_SCISSOR;
    VkPipelineDynamicStateCreateInfo dynamic = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                                .dynamicStateCount = 1, .pDynamicStates = &clip};
    VkGraphicsPipelineCreateInfo info = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2,
                                         .pStages = stages, .pVertexInputState = &input,
                                         .pInputAssemblyState = &assembly, .pViewportState = &viewport,
                                         .pRasterizationState = &raster, .pMultisampleState = &ms,
                                         .pColorBlendState = &blend, .pDepthStencilState = &order,
                                         .pDynamicState = &dynamic, .layout = a->layout,
                                         .renderPass = a->pass};
    return a->vk.fn.vkCreateGraphicsPipelines(a->vk.device, VK_NULL_HANDLE, 1, &info, NULL, out);
}

/* ── what each picture has of its own ──────────────────────────────────── */

/* A picture's quads: a buffer the vertex shader reads, and the set that names it. */
static VkResult make_quads(struct accel *a, uint32_t i) {
    VkDescriptorSetAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                         .descriptorPool = a->pool, .descriptorSetCount = 1,
                                         .pSetLayouts = &a->quads_layout};
    VkDescriptorBufferInfo range = {.range = VK_WHOLE_SIZE};
    VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .descriptorCount = 1,
                                  .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &range};
    VkResult r = gh_buffer_create(&a->vk, ACCEL_QUADS_MAX * sizeof(struct accel_quad),
                                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &a->quads[i]);
    r = r != VK_SUCCESS ? r : a->vk.fn.vkAllocateDescriptorSets(a->vk.device, &alloc, &a->quad_sets[i]);
    if (r == VK_SUCCESS) {
        range.buffer = a->quads[i].buffer, write.dstSet = a->quad_sets[i];
        a->vk.fn.vkUpdateDescriptorSets(a->vk.device, 1, &write, 0, NULL);
    }
    return r;
}

/* Its command buffer, the fence of its last frame (signalled: there was
 * none), and a pair of semaphores. */
static VkResult make_frame(struct accel *a, uint32_t i) {
    VkCommandBufferAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                         .commandPool = a->commands, .commandBufferCount = 1};
    VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkResult r = a->vk.fn.vkAllocateCommandBuffers(a->vk.device, &alloc, &a->cmds[i]);
    r = r != VK_SUCCESS ? r : a->vk.fn.vkCreateFence(a->vk.device, &fence, NULL, &a->fences[i]);
    r = r != VK_SUCCESS ? r : a->k.create_semaphore(a->vk.device, &sem, NULL, &a->acquired[i]);
    r = r != VK_SUCCESS ? r : a->k.create_semaphore(a->vk.device, &sem, NULL, &a->rendered[i]);
    return r != VK_SUCCESS ? r : make_quads(a, i);
}

static VkResult make_frames(struct accel *a) {
    VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                    .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                    .queueFamilyIndex = a->vk.queue_family};
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, IMAGES_MAX};
    VkDescriptorPoolCreateInfo sets = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = IMAGES_MAX,
                                       .poolSizeCount = 1, .pPoolSizes = &size};
    VkResult r = a->vk.fn.vkCreateCommandPool(a->vk.device, &pool, NULL, &a->commands);
    r = r != VK_SUCCESS ? r : a->vk.fn.vkCreateDescriptorPool(a->vk.device, &sets, NULL, &a->pool);
    for (uint32_t i = 0; i < a->nimages && r == VK_SUCCESS; i++) {
        r = make_frame(a, i);
    }
    return r;
}

/* ── opening ───────────────────────────────────────────────────────────── */

/* A number for a new picture: a freed one, or the next. ACCEL_TEXTURES_MAX when there is none. */
static uint32_t free_texture_number(const struct accel *a) {
    for (uint32_t i = 1; i < a->ntextures; i++) {
        if (!a->texture_used[i]) {
            return i;
        }
    }
    return a->ntextures;
}

/* A picture sampled with `filter`. */
static uint32_t new_texture(struct accel *a, uint32_t width, uint32_t height, const uint8_t *bgra, VkFilter filter) {
    uint32_t i = free_texture_number(a);
    if (i >= ACCEL_TEXTURES_MAX || width == 0u || height == 0u ||
        gh_texture_create_filtered(&a->vk, width, height, VK_FORMAT_B8G8R8A8_UNORM, filter, bgra, &a->textures[i]) !=
            VK_SUCCESS) {
        return 0;
    }
    a->texture_used[i] = true;
    a->ntextures = i >= a->ntextures ? i + 1u : a->ntextures;
    return i;
}

uint32_t accel_texture(struct accel *a, uint32_t width, uint32_t height, const uint8_t *bgra) {
    return new_texture(a, width, height, bgra, VK_FILTER_NEAREST);
}

/* Why a program's memory was not taken, said a few times: "not shared" in the
 * display server's log had no reason, and the reason is the whole of it. */
static void say_why_not(const struct accel *a, uint32_t number, uint32_t width, uint32_t height, VkResult r) {
    static uint32_t said;
    if (said++ < 4u) {
        fprintf(stderr, "accel: %ux%u not taken as a picture: %s (picture number %u of %u, into the back buffer: %s)\n",
                width, height, gh_vk_result_name(r), number, (uint32_t)ACCEL_TEXTURES_MAX, a->onto ? "yes" : "no");
    }
}

uint32_t accel_texture_onto(struct accel *a, int dmabuf, uint32_t width, uint32_t height, uint64_t offset,
                            uint32_t stride) {
    struct gh_layout at = {width, height, offset, stride};
    uint32_t i = free_texture_number(a);
    VkResult r = VK_ERROR_TOO_MANY_OBJECTS;
    if (a->onto && i < ACCEL_TEXTURES_MAX && width != 0u && height != 0u) {
        r = gh_texture_import(&a->vk, dmabuf, &at, VK_FORMAT_B8G8R8A8_UNORM, VK_FILTER_NEAREST, &a->textures[i]);
    }
    if (r != VK_SUCCESS) {
        say_why_not(a, i, width, height, r);
        return 0;
    }
    a->texture_used[i] = true;
    a->ntextures = i >= a->ntextures ? i + 1u : a->ntextures;
    return i;
}

uint32_t accel_texture_smooth(struct accel *a, uint32_t width, uint32_t height, const uint8_t *bgra) {
    return new_texture(a, width, height, bgra, VK_FILTER_LINEAR);
}

/* A mapped buffer of at least `bytes`, made anew when the one there is smaller. */
static VkResult room_in(struct accel *a, struct gh_buffer *b, VkDeviceSize bytes, VkBufferUsageFlags usage) {
    if (b->size >= bytes) {
        return VK_SUCCESS;
    }
    gh_buffer_destroy(&a->vk, b);
    return gh_buffer_create(&a->vk, bytes, usage, b);
}

/* The waiting uploads into a command buffer being recorded, before its render pass. */
static void record_uploads(struct accel *a, VkCommandBuffer cmd) {
    for (uint32_t i = 0; i < a->nuploads; i++) {
        gh_record_texture_update(&a->vk, cmd, &a->textures[a->uploads[i].texture], &a->staging, &a->uploads[i].part);
    }
    a->nuploads = 0, a->staged = 0;
}

static void upload_alone(struct gh_vk *vk, VkCommandBuffer cmd, void *user) {
    record_uploads(user, cmd);
}

/* Room for one more part of `bytes`: the staging buffer there, the GPU done
 * with what the last frame staged, and when the waiting parts fill either
 * limit, those uploaded now in commands of their own. */
static bool room_to_stage(struct accel *a, VkDeviceSize bytes) {
    if (bytes > STAGING_BYTES || room_in(a, &a->staging, STAGING_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != VK_SUCCESS) {
        return false;
    }
    if (a->nuploads == 0u && accel_finish(a) != 0) {
        return false;
    }
    if (a->nuploads == UPLOADS_MAX || a->staged + bytes > STAGING_BYTES) {
        return gh_buffer_flush(&a->vk, &a->staging) == VK_SUCCESS &&
               gh_submit_once(&a->vk, upload_alone, a, 10000u) == VK_SUCCESS;
    }
    return true;
}

int accel_texture_update(struct accel *a, uint32_t texture, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                         const uint8_t *bgra, uint32_t stride) {
    VkDeviceSize bytes = (VkDeviceSize)w * h * 4u;
    uint8_t *to;
    if (texture == 0u || texture >= a->ntextures || !a->texture_used[texture] || w == 0u || h == 0u ||
        x + w > a->textures[texture].image.width || y + h > a->textures[texture].image.height ||
        !room_to_stage(a, bytes)) {
        return -1;
    }
    to = (uint8_t *)a->staging.map + a->staged;
    for (uint32_t row = 0; row < h; row++) {
        memcpy(to + (size_t)row * w * 4u, bgra + (size_t)(y + row) * stride + (size_t)x * 4u, (size_t)w * 4u);
    }
    a->uploads[a->nuploads++] = (struct upload){texture, {a->staged, x, y, w, h}};
    a->staged += bytes;
    return 0;
}

void accel_texture_free(struct accel *a, uint32_t texture) {
    if (texture == 0u || texture >= a->ntextures || !a->texture_used[texture] || accel_finish(a) != 0) {
        return;
    }
    if (a->nuploads != 0u && /* none may wait for a picture that is gone */
        (gh_buffer_flush(&a->vk, &a->staging) != VK_SUCCESS || gh_submit_once(&a->vk, upload_alone, a, 10000u) != VK_SUCCESS)) {
        return;
    }
    gh_texture_destroy(&a->vk, &a->textures[texture]);
    a->texture_used[texture] = false;
}

/* Texture 0: one white pixel, what a plain colour is multiplied with. */
static VkResult make_white(struct accel *a) {
    static const uint8_t white[4] = {255, 255, 255, 255};
    a->ntextures = 0;
    (void)accel_texture(a, 1, 1, white);
    return a->ntextures == 1 ? VK_SUCCESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

static VkResult set_up(struct accel *a, uint32_t width, uint32_t height, const char **step) {
    VkResult r;
    *step = "opening Vulkan", r = open_vulkan(a);
    if (r == VK_SUCCESS) {
        *step = "the pictures to draw into";
        r = a->onto ? picture_onto(a, width, height) : a->offscreen ? own_pictures(a, width, height) : on_the_display(a);
    }
    if (r == VK_SUCCESS) {
        a->one_pass = getenv("ACCEL_ONE_PASS") != NULL;
        *step = "the render pass and targets", r = make_depth(a);
        r = r != VK_SUCCESS ? r : make_pass(a), r = r != VK_SUCCESS ? r : make_targets(a);
    }
    if (r == VK_SUCCESS) {
        *step = "the pipelines", r = make_layouts(a);
        for (uint32_t p = 0; p < PIPELINES && r == VK_SUCCESS; p++) {
            r = make_pipeline(a, (enum accel_paints)p, &a->pipelines[p]);
        }
    }
    if (r == VK_SUCCESS) {
        *step = "the frames", r = make_frames(a), r = r != VK_SUCCESS ? r : make_white(a);
    }
    return r;
}

/* The renderer `a` (its mode set) brought up, or freed with the step that failed said. */
static struct accel *opened(struct accel *a, uint32_t width, uint32_t height) {
    const char *step = "memory";
    VkResult r = a != NULL ? set_up(a, width, height, &step) : VK_ERROR_OUT_OF_HOST_MEMORY;
    if (r != VK_SUCCESS) {
        fprintf(stderr, "accelerant: %s: %s\n", step, gh_vk_result_name(r));
        free(a); /* what Vulkan made is left to the process's end: a renderer that cannot open ends the program */
        return NULL;
    }
    return a;
}

struct accel *accel_open(bool offscreen, uint32_t width, uint32_t height) {
    struct accel *a = calloc(1, sizeof *a);
    if (a != NULL) {
        a->offscreen = offscreen;
    }
    return opened(a, width, height);
}

struct accel *accel_open_onto(int dmabuf, uint32_t width, uint32_t height, uint32_t stride) {
    struct accel *a = calloc(1, sizeof *a);
    if (a != NULL) {
        a->offscreen = a->onto = true;
        a->onto_fd = dmabuf, a->onto_fd_second = -1, a->onto_stride = stride;
    }
    return opened(a, width, height);
}

struct accel *accel_open_onto_two(int first, int second, uint32_t width, uint32_t height, uint32_t stride) {
    struct accel *a = calloc(1, sizeof *a);
    if (a != NULL) {
        a->offscreen = a->onto = true;
        a->onto_fd = first, a->onto_fd_second = second, a->onto_stride = stride;
    }
    return opened(a, width, height);
}

uint32_t accel_drawn_into(const struct accel *a) {
    return a->last;
}

void accel_close(struct accel *a) {
    if (a != NULL) {
        (void)accel_finish(a);
        gh_vk_close(&a->vk);
        free(a);
    }
}

void accel_size(const struct accel *a, uint32_t *width, uint32_t *height) {
    *width = a->extent.width, *height = a->extent.height;
}

/* ── a frame ───────────────────────────────────────────────────────────── */

static void clear_value(uint32_t color, VkClearValue *out) {
    out->color.float32[0] = (float)((color >> 16) & 0xffu) / 255.0f;
    out->color.float32[1] = (float)((color >> 8) & 0xffu) / 255.0f;
    out->color.float32[2] = (float)(color & 0xffu) / 255.0f;
    out->color.float32[3] = (float)(color >> 24) / 255.0f;
}

/* One draw a batch: its clip, its picture, its run of quads. */
/* `count` quads from `first`: in the list's order as one draw, or last
 * first as a draw each (a draw is microseconds; what would turn one draw
 * around is a push constant, which is not: see accel.vert). */
static void draw_run(struct accel *a, VkCommandBuffer cmd, uint32_t first, uint32_t count, bool last_first) {
    if (!last_first) {
        a->vk.fn.vkCmdDraw(cmd, 6, count, 0, first);
        return;
    }
    for (uint32_t i = count; i > 0u; i--) {
        a->vk.fn.vkCmdDraw(cmd, 6, 1, 0, first + i - 1u);
    }
}

/* A picture's number, or the white pixel's for one that is not there. */
static uint32_t picture(const struct accel *a, uint32_t number) {
    return number < a->ntextures && a->texture_used[number] ? number : 0u;
}

/* The batch's clip and pictures for the draws that follow. */
static void bind_batch(struct accel *a, VkCommandBuffer cmd, const struct accel_batch *batch) {
    VkRect2D clip = {{batch->clip_x, batch->clip_y}, {(uint32_t)batch->clip_w, (uint32_t)batch->clip_h}};
    a->k.set_scissor(cmd, 0, 1, &clip);
    a->vk.fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, a->layout, 0, 1,
                                     &a->textures[picture(a, batch->texture)].set, 0, NULL);
    if (batch->mask != 0u) {
        a->vk.fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, a->layout, 2, 1,
                                         &a->textures[picture(a, batch->mask)].set, 0, NULL);
    }
}

/* The batch's runs that are solid, or those that are not, each by its own
 * shader: solid ones last quad first, the others in the list's order. */
static void record_runs(struct accel *a, VkCommandBuffer cmd, const struct accel_list *list,
                        const struct accel_batch *batch, bool solid) {
    uint32_t end = batch->first + batch->count;
    bool bound = false;
    for (uint32_t from = batch->first; from < end;) {
        uint32_t to = accel_run_end(list, batch, from);
        enum accel_paints paints = accel_quad_paints(&list->quads[from]);
        if ((paints >= ACCEL_PAINTS_SOLID) == solid) {
            if (!bound) { /* only for a batch that draws */
                bind_batch(a, cmd, batch);
                bound = true;
            }
            a->vk.fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, a->pipelines[paints]);
            draw_run(a, cmd, from, to - from, solid);
        }
        from = to;
    }
}

/* Solid first, the last batch first: what is drawn later in the list is
 * nearer, and a pixel a nearer solid quad has taken is shed by the depth
 * test before it costs a shader. Then everything else, blended, in order;
 * what a solid quad above it hides is shed the same way. */
static void record_batches(struct accel *a, VkCommandBuffer cmd, const struct accel_list *list) {
    for (uint32_t b = list->nb; !a->one_pass && b > 0u; b--) {
        record_runs(a, cmd, list, &list->batches[b - 1u], true);
    }
    for (uint32_t b = 0; b < list->nb; b++) {
        const struct accel_batch *batch = &list->batches[b];
        if (a->one_pass) { /* the control: every quad by the long shader, blended, in the list's order */
            bind_batch(a, cmd, batch);
            a->vk.fn.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, a->pipelines[ACCEL_PAINTS_SHAPES]);
            draw_run(a, cmd, batch->first, batch->count, false);
        } else {
            record_runs(a, cmd, list, batch, false);
        }
    }
}

/* Picture i's quads into its buffer and its commands recorded anew. */
static VkResult record(struct accel *a, uint32_t i, const struct accel_list *list, uint32_t clear) {
    VkCommandBuffer cmd = a->cmds[i];
    VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VkClearValue cleared[2] = {{.color = {{0}}}, {.depthStencil = {1.0f, 0}}};
    bool fresh = a->onto && a->covers;
    VkRenderPassBeginInfo pass = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                  .renderPass = fresh ? a->pass_fresh : a->pass,
                                  .framebuffer = fresh ? a->framebuffers_fresh[i] : a->framebuffers[i],
                                  .renderArea = a->onto ? a->area : (VkRect2D){{0, 0}, a->extent},
                                  .clearValueCount = 2u, .pClearValues = cleared};
    float size[2] = {(float)a->extent.width, (float)a->extent.height};
    VkResult r;
    clear_value(clear, &cleared[0]);
    memcpy(a->quads[i].map, list->quads, (size_t)list->n * sizeof(struct accel_quad));
    r = gh_buffer_flush(&a->vk, &a->quads[i]);
    r = r != VK_SUCCESS || a->nuploads == 0u ? r : gh_buffer_flush(&a->vk, &a->staging);
    r = r != VK_SUCCESS ? r : a->vk.fn.vkBeginCommandBuffer(cmd, &begin);
    record_uploads(a, cmd);
    a->vk.fn.vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
    a->vk.fn.vkCmdPushConstants(cmd, a->layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof size, size);
    a->vk.fn.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, a->layout, 1, 1, &a->quad_sets[i], 0, NULL);
    record_batches(a, cmd, list);
    a->vk.fn.vkCmdEndRenderPass(cmd);
    return r != VK_SUCCESS ? r : a->vk.fn.vkEndCommandBuffer(cmd);
}

/* Which picture to draw into, free of its last frame: the swapchain's next,
 * or the next of its own in turn. */
static VkResult next_picture(struct accel *a, uint32_t *i) {
    VkResult r = VK_SUCCESS;
    *i = a->slot;
    if (!a->offscreen) {
        r = a->k.acquire(a->vk.device, a->swapchain, WAIT_NS, a->acquired[a->slot], VK_NULL_HANDLE, i);
    }
    r = r != VK_SUCCESS ? r : a->vk.fn.vkWaitForFences(a->vk.device, 1, &a->fences[*i], VK_TRUE, WAIT_NS);
    return r != VK_SUCCESS ? r : a->k.reset_fences(a->vk.device, 1, &a->fences[*i]);
}

static VkResult hand_over(struct accel *a, uint32_t i) {
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    uint32_t sems = a->offscreen ? 0u : 1u;
    VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = sems,
                           .pWaitSemaphores = &a->acquired[a->slot], .pWaitDstStageMask = &stage,
                           .commandBufferCount = 1, .pCommandBuffers = &a->cmds[i], .signalSemaphoreCount = sems,
                           .pSignalSemaphores = &a->rendered[a->slot]};
    VkPresentInfoKHR present = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1,
                                .pWaitSemaphores = &a->rendered[a->slot], .swapchainCount = 1,
                                .pSwapchains = &a->swapchain, .pImageIndices = &i};
    VkResult r = a->vk.fn.vkQueueSubmit(a->vk.queue, 1, &submit, a->fences[i]);
    return r != VK_SUCCESS || a->offscreen ? r : a->k.present(a->vk.queue, &present);
}

int accel_frame(struct accel *a, const struct accel_list *list, uint32_t clear, struct accel_times *times) {
    uint32_t i = 0;
    double t0 = now_ms(), t1, t2;
    VkResult r = list->n <= ACCEL_QUADS_MAX ? next_picture(a, &i) : VK_ERROR_TOO_MANY_OBJECTS;
    t1 = now_ms();
    r = r != VK_SUCCESS ? r : record(a, i, list, clear);
    t2 = now_ms();
    r = r != VK_SUCCESS ? r : hand_over(a, i);
    a->last = i;
    a->slot = (a->slot + 1u) % a->nimages;
    if (times != NULL) {
        times->waited = t1 - t0, times->listed = t2 - t1, times->handed = now_ms() - t2;
    }
    return (int)r;
}

int accel_frame_in(struct accel *a, const struct accel_list *list, int32_t x, int32_t y, int32_t w, int32_t h,
                   bool covers, struct accel_times *times) {
    if (!a->onto || x < 0 || y < 0 || w <= 0 || h <= 0 || (uint32_t)(x + w) > a->extent.width ||
        (uint32_t)(y + h) > a->extent.height) {
        return (int)VK_ERROR_UNKNOWN;
    }
    a->area = (VkRect2D){{x, y}, {(uint32_t)w, (uint32_t)h}};
    a->covers = covers;
    return accel_frame(a, list, 0, times);
}

int accel_finish(struct accel *a) {
    return (int)a->k.wait_idle(a->vk.queue);
}

/* ── looking at a picture ──────────────────────────────────────────────── */

struct snapshot {
    struct accel *a;
    struct gh_buffer pixels;
};

static void copy_out(struct gh_vk *vk, VkCommandBuffer cmd, void *user) {
    struct snapshot *s = user;
    VkBufferImageCopy all = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                             .imageExtent = {s->a->extent.width, s->a->extent.height, 1}};
    vk->fn.vkCmdCopyImageToBuffer(cmd, s->a->images[s->a->last], VK_IMAGE_LAYOUT_GENERAL, s->pixels.buffer, 1, &all);
}

/* What a read of parts records: each part to the place in the buffer its pixels have in the whole picture. */
struct parts_out {
    struct accel *a;
    const int32_t (*parts)[4];
    uint32_t n;
};

static void copy_parts_out(struct gh_vk *vk, VkCommandBuffer cmd, void *user) {
    const struct parts_out *o = user;
    VkBufferImageCopy regions[ACCEL_READ_PARTS];
    for (uint32_t i = 0; i < o->n; i++) {
        const int32_t *p = o->parts[i];
        regions[i] = (VkBufferImageCopy){
            .bufferOffset = ((VkDeviceSize)p[1] * o->a->extent.width + (VkDeviceSize)p[0]) * 4u,
            .bufferRowLength = o->a->extent.width,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {p[0], p[1], 0},
            .imageExtent = {(uint32_t)p[2], (uint32_t)p[3], 1}};
    }
    vk->fn.vkCmdCopyImageToBuffer(cmd, o->a->images[o->a->last], VK_IMAGE_LAYOUT_GENERAL, o->a->readback.buffer, o->n,
                                  regions);
}

static bool inside_the_picture(const struct accel *a, const int32_t p[4]) {
    return p[0] >= 0 && p[1] >= 0 && p[2] > 0 && p[3] > 0 && (uint32_t)(p[0] + p[2]) <= a->extent.width &&
           (uint32_t)(p[1] + p[3]) <= a->extent.height;
}

int accel_read_parts(struct accel *a, uint8_t *bgra, uint32_t stride, const int32_t (*parts)[4], uint32_t n) {
    struct parts_out o = {a, parts, n};
    size_t row = (size_t)a->extent.width * 4u;
    if (!a->offscreen || n == 0u || n > ACCEL_READ_PARTS || accel_finish(a) != 0 ||
        room_in(a, &a->readback, (VkDeviceSize)row * a->extent.height, VK_BUFFER_USAGE_TRANSFER_DST_BIT) != VK_SUCCESS) {
        return -1;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (!inside_the_picture(a, parts[i])) {
            return -1;
        }
    }
    if (gh_submit_once(&a->vk, copy_parts_out, &o, 5000) != VK_SUCCESS || gh_buffer_invalidate(&a->vk, &a->readback) != VK_SUCCESS) {
        return -1;
    }
    for (uint32_t i = 0; i < n; i++) {
        for (int32_t y = parts[i][1]; y < parts[i][1] + parts[i][3]; y++) {
            size_t at = (size_t)parts[i][0] * 4u;
            memcpy(bgra + (size_t)y * stride + at, (const uint8_t *)a->readback.map + (size_t)y * row + at,
                   (size_t)parts[i][2] * 4u);
        }
    }
    return 0;
}

int accel_read(struct accel *a, uint8_t *bgra, uint32_t stride) {
    const int32_t all[1][4] = {{0, 0, (int32_t)a->extent.width, (int32_t)a->extent.height}};
    return accel_read_parts(a, bgra, stride, all, 1);
}

int accel_snapshot(struct accel *a, const char *path) {
    struct snapshot s = {.a = a};
    size_t bytes = (size_t)a->extent.width * a->extent.height * 4u;
    uint8_t *px;
    int rc = -1;
    if (!a->offscreen || accel_finish(a) != 0 ||
        gh_buffer_create(&a->vk, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &s.pixels) != VK_SUCCESS) {
        return -1;
    }
    if (gh_submit_once(&a->vk, copy_out, &s, 5000) == VK_SUCCESS && gh_buffer_invalidate(&a->vk, &s.pixels) == VK_SUCCESS) {
        px = s.pixels.map;
        for (size_t i = 0; i < bytes; i += 4u) { /* B, G, R, A in memory: the file wants R first */
            uint8_t b = px[i];
            px[i] = px[i + 2u], px[i + 2u] = b;
        }
        rc = gh_ppm_save(path, a->extent.width, a->extent.height, (size_t)a->extent.width * 4u, px);
    }
    gh_buffer_destroy(&a->vk, &s.pixels);
    return rc;
}
