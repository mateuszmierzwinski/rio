// SPDX-License-Identifier: MIT
//
// The GPU test ladder's harness (plan A7.1): a headless Vulkan context, PPM
// output, checksums and millisecond timing, shared by T1..T7 (tests/gpu).
//
// Headless means no window-system integration at all: no surface or swapchain
// extension is asked for, so the same program runs on mainline Linux (the
// oracle, track A) and on minikern (track D) with nothing but a render node.
//
// The Vulkan loader is opened at run time (dlopen "libvulkan.so.1") and every
// entry point is fetched through vkGetInstanceProcAddr / vkGetDeviceProcAddr.
// Nothing links against -lvulkan, so the harness builds on any host with only
// the Khronos headers, for glibc and for musl alike.
#ifndef RIO_TESTS_GPU_HARNESS_H
#define RIO_TESTS_GPU_HARNESS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

// GH_INSTANCE_FNS lists the instance-level entry points the ladder uses; each
// becomes a member of struct gh_vk_fns, loaded by gh_vk_open.
#define GH_INSTANCE_FNS(X)                                                     \
	X(vkDestroyInstance)                                                   \
	X(vkEnumeratePhysicalDevices)                                          \
	X(vkGetPhysicalDeviceProperties)                                       \
	X(vkGetPhysicalDeviceFeatures)                                         \
	X(vkGetPhysicalDeviceQueueFamilyProperties)                            \
	X(vkGetPhysicalDeviceMemoryProperties)                                 \
	X(vkGetPhysicalDeviceFormatProperties)                                 \
	X(vkCreateDevice)                                                      \
	X(vkGetDeviceProcAddr)

// GH_DEVICE_FNS lists the device-level entry points, loaded per device. A test
// that needs another one adds it here, never loads it on its own.
#define GH_DEVICE_FNS(X)                                                       \
	X(vkDestroyDevice)                                                     \
	X(vkGetDeviceQueue)                                                    \
	X(vkDeviceWaitIdle)                                                    \
	X(vkQueueSubmit)                                                       \
	X(vkQueueWaitIdle)                                                     \
	X(vkCreateBuffer)                                                      \
	X(vkDestroyBuffer)                                                     \
	X(vkGetBufferMemoryRequirements)                                       \
	X(vkCreateImage)                                                       \
	X(vkDestroyImage)                                                      \
	X(vkGetImageMemoryRequirements)                                        \
	X(vkAllocateMemory)                                                    \
	X(vkFreeMemory)                                                        \
	X(vkBindBufferMemory)                                                  \
	X(vkBindImageMemory)                                                   \
	X(vkMapMemory)                                                         \
	X(vkUnmapMemory)                                                       \
	X(vkFlushMappedMemoryRanges)                                           \
	X(vkInvalidateMappedMemoryRanges)                                      \
	X(vkCreateCommandPool)                                                 \
	X(vkDestroyCommandPool)                                                \
	X(vkAllocateCommandBuffers)                                            \
	X(vkFreeCommandBuffers)                                                \
	X(vkBeginCommandBuffer)                                                \
	X(vkEndCommandBuffer)                                                  \
	X(vkCreateFence)                                                       \
	X(vkDestroyFence)                                                      \
	X(vkWaitForFences)                                                     \
	X(vkCmdFillBuffer)                                                     \
	X(vkCmdCopyBuffer)                                                     \
	X(vkCmdPipelineBarrier)                                                \
	X(vkCreateShaderModule)                                                \
	X(vkDestroyShaderModule)                                               \
	X(vkCreateDescriptorSetLayout)                                         \
	X(vkDestroyDescriptorSetLayout)                                        \
	X(vkCreatePipelineLayout)                                              \
	X(vkDestroyPipelineLayout)                                             \
	X(vkCreateComputePipelines)                                            \
	X(vkDestroyPipeline)                                                   \
	X(vkCreateDescriptorPool)                                              \
	X(vkDestroyDescriptorPool)                                             \
	X(vkAllocateDescriptorSets)                                            \
	X(vkUpdateDescriptorSets)                                              \
	X(vkCmdBindPipeline)                                                   \
	X(vkCmdBindDescriptorSets)                                             \
	X(vkCmdPushConstants)                                                  \
	X(vkCmdDispatch)                                                       \
	X(vkCreateImageView)                                                   \
	X(vkDestroyImageView)                                                  \
	X(vkCreateRenderPass)                                                  \
	X(vkDestroyRenderPass)                                                 \
	X(vkCreateFramebuffer)                                                 \
	X(vkDestroyFramebuffer)                                                \
	X(vkCreateGraphicsPipelines)                                           \
	X(vkCreateSampler)                                                     \
	X(vkDestroySampler)                                                    \
	X(vkCmdBeginRenderPass)                                                \
	X(vkCmdEndRenderPass)                                                  \
	X(vkCmdDraw)                                                           \
	X(vkCmdCopyImageToBuffer)                                              \
	X(vkCmdCopyBufferToImage)

#define GH_FN_MEMBER(name) PFN_##name name;

// gh_vk_fns is the dispatch table: global, instance and device entry points.
struct gh_vk_fns {
	PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
	PFN_vkCreateInstance vkCreateInstance;
	PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion;
	GH_INSTANCE_FNS(GH_FN_MEMBER)
	GH_DEVICE_FNS(GH_FN_MEMBER)
};

// gh_vk is one headless context: the loader, an instance, the chosen physical
// device, a logical device with one queue, and that device's memory types.
struct gh_vk {
	void *loader;
	struct gh_vk_fns fn;
	VkInstance instance;
	VkPhysicalDevice physical;
	VkPhysicalDeviceProperties properties;
	VkPhysicalDeviceMemoryProperties memory;
	uint32_t queue_family;
	VkQueueFlags queue_flags;
	VkDevice device;
	VkQueue queue;
};

// gh_vk_options says which device to take. A zero value takes the first device
// whose queue family offers compute (graphics is reported, not required).
struct gh_vk_options {
	const char *application;   // VkApplicationInfo name; NULL = "rio-gpu-test"
	const char *device_name;   // substring of deviceName to prefer; NULL = any
	int need_graphics;         // 1: skip devices with no graphics queue
	const char *const *device_extensions; // enabled on the device; NULL = none
	uint32_t device_extension_count;
	const char *const *instance_extensions; // enabled on the instance; NULL = none
	uint32_t instance_extension_count;
	// 1: the queue is asked for at high global priority (VK_KHR_global_priority,
	// enabled for that attempt beside device_extensions): a display server's, so that a
	// client that fills the GPU does not hold up the frame everybody sees. A
	// driver or kernel that refuses gets the queue at its usual priority.
	int high_priority;
};

// gh_vk_options_from_env fills options from the environment: RIO_VK_DEVICE is
// a deviceName substring (e.g. "PowerVR", "llvmpipe"). Unset leaves it NULL.
void gh_vk_options_from_env(struct gh_vk_options *opts);

// gh_vk_open loads the loader, creates an instance (API 1.1, no layers, no
// extensions), picks a device by opts and creates a logical device with one
// queue. On failure it returns the VkResult and leaves ctx closed; the reason
// is written to err (when not NULL). VK_ERROR_INITIALIZATION_FAILED stands for
// "no loader" and VK_ERROR_INCOMPATIBLE_DRIVER for "no matching device".
VkResult gh_vk_open(struct gh_vk *ctx, const struct gh_vk_options *opts,
		    FILE *err);

// gh_vk_close destroys the device, the instance and unloads the loader. Safe
// on a context gh_vk_open failed to open, and safe to call twice.
void gh_vk_close(struct gh_vk *ctx);

// gh_vk_result_name is VkResult's enumerator name ("VK_ERROR_DEVICE_LOST"),
// or "VK_RESULT_<n>" for a value this harness does not know.
const char *gh_vk_result_name(VkResult r);

// gh_find_memory_type returns the index of the first memory type allowed by
// type_bits (from VkMemoryRequirements) that has every flag in wanted, or -1.
int gh_find_memory_type(const VkPhysicalDeviceMemoryProperties *mem,
			uint32_t type_bits, VkMemoryPropertyFlags wanted);

// gh_buffer is a buffer, its memory and (when host-visible) its mapping.
struct gh_buffer {
	VkBuffer buffer;
	VkDeviceMemory memory;
	VkDeviceSize size;
	int coherent;  // 1 when the memory is HOST_COHERENT (no flush needed)
	void *map;     // non-NULL when mapped
};

// gh_buffer_create makes a host-visible buffer of size bytes with usage, bound
// and mapped. Coherent memory is preferred; non-coherent memory is used when it
// is all there is, and gh_buffer_flush / gh_buffer_invalidate then matter.
VkResult gh_buffer_create(struct gh_vk *ctx, VkDeviceSize size,
			  VkBufferUsageFlags usage, struct gh_buffer *out);

// gh_buffer_destroy unmaps and frees the buffer; safe on a zeroed gh_buffer.
void gh_buffer_destroy(struct gh_vk *ctx, struct gh_buffer *b);

// gh_buffer_flush makes host writes visible to the device (non-coherent
// memory only; a no-op for coherent memory).
VkResult gh_buffer_flush(struct gh_vk *ctx, const struct gh_buffer *b);

// gh_buffer_invalidate makes device writes visible to the host (non-coherent
// memory only; a no-op for coherent memory).
VkResult gh_buffer_invalidate(struct gh_vk *ctx, const struct gh_buffer *b);

// gh_record_fn records commands into cmd for gh_submit_once.
typedef void (*gh_record_fn)(struct gh_vk *ctx, VkCommandBuffer cmd,
			     void *user);

// gh_submit_once records one primary command buffer with record, submits it
// to the context's queue and waits up to timeout_ms for its fence. A timeout
// returns VK_TIMEOUT: the GPU did not finish, which a test reports as a hang.
// On VK_TIMEOUT the pool, command buffer and fence are deliberately leaked:
// the device may still be reading them, and freeing them would be undefined.
VkResult gh_submit_once(struct gh_vk *ctx, gh_record_fn record, void *user,
			uint32_t timeout_ms);

// GH_MAX_STORAGE_BUFFERS bounds the storage buffers of one compute pipeline.
#define GH_MAX_STORAGE_BUFFERS 4u

// gh_compute is a compute pipeline with its layout and one descriptor set of
// storage buffers at bindings 0..n-1 of set 0.
struct gh_compute {
	VkShaderModule module;
	VkDescriptorSetLayout set_layout;
	VkPipelineLayout layout;
	VkPipeline pipeline;
	VkDescriptorPool pool;
	VkDescriptorSet set;
	uint32_t push_size;
};

// gh_compute_create builds a compute pipeline from SPIR-V (entry "main") whose
// set 0 holds n_buffers storage buffers, bound to buffers[0..n-1], and whose
// push-constant block is push_size bytes (0 = none).
VkResult gh_compute_create(struct gh_vk *ctx, const uint32_t *spv, size_t spv_size,
			   uint32_t push_size, const struct gh_buffer *const *buffers,
			   uint32_t n_buffers, struct gh_compute *out);

// gh_compute_destroy frees what gh_compute_create made; safe on a zeroed one.
void gh_compute_destroy(struct gh_vk *ctx, struct gh_compute *c);

// gh_compute_record binds c, pushes push (c->push_size bytes) and dispatches
// groups_x x groups_y x 1 workgroups.
void gh_compute_record(struct gh_vk *ctx, VkCommandBuffer cmd, const struct gh_compute *c,
		       const void *push, uint32_t groups_x, uint32_t groups_y);

// gh_image is a device-local 2D image with one mip level and a view.
struct gh_image {
	VkImage image;
	VkDeviceMemory memory;
	VkImageView view;
	uint32_t width, height;
	VkFormat format;
};

// gh_image_create makes a width x height image of format with usage, in
// device-local memory (any memory type the image allows when there is none),
// and a colour view of it. Layout starts UNDEFINED.
VkResult gh_image_create(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
			 VkImageUsageFlags usage, struct gh_image *out);

// gh_layout says where an imported picture lies in its memory: its size, the
// byte its first row starts at and the bytes from one row to the next.
struct gh_layout {
	uint32_t width, height;
	VkDeviceSize offset, row_pitch;
};

// gh_image_import makes an image whose pixels are the memory behind a dma-buf
// descriptor (which stays the caller's), rows as `at` says, no other format
// tricks (the linear layout). The device must have been opened with
// VK_KHR_external_memory_fd, VK_EXT_external_memory_dma_buf,
// VK_KHR_image_format_list and VK_EXT_image_drm_format_modifier. Layout
// starts UNDEFINED; what the memory holds is the caller's to keep in mind.
VkResult gh_image_import(struct gh_vk *ctx, int dmabuf, const struct gh_layout *at, VkFormat format,
			 VkImageUsageFlags usage, struct gh_image *out);

// gh_image_destroy frees the image; safe on a zeroed one.
void gh_image_destroy(struct gh_vk *ctx, struct gh_image *img);

// gh_target is a render pass with one colour attachment (cleared, stored,
// left in TRANSFER_SRC_OPTIMAL for readback) and its framebuffer on an image.
struct gh_target {
	VkRenderPass pass;
	VkFramebuffer framebuffer;
	uint32_t width, height;
};

// gh_target_create makes the render pass and framebuffer for img.
VkResult gh_target_create(struct gh_vk *ctx, const struct gh_image *img, struct gh_target *out);

// gh_target_destroy frees the target; safe on a zeroed one.
void gh_target_destroy(struct gh_vk *ctx, struct gh_target *t);

// gh_graphics is a graphics pipeline for a gh_target: a vertex and a fragment
// shader, triangles from gl_VertexIndex (no vertex input), a fixed viewport
// covering the target, optional alpha blending, and an optional descriptor
// set layout (set 0) for what the fragment shader samples.
struct gh_graphics {
	VkShaderModule vert, frag;
	VkPipelineLayout layout;
	VkPipeline pipeline;
};

// gh_graphics_spec says what gh_graphics_create builds.
struct gh_graphics_spec {
	const uint32_t *vert_spv;
	size_t vert_size;
	const uint32_t *frag_spv;
	size_t frag_size;
	int blend;                       // 1: src-alpha over one-minus-src-alpha
	VkDescriptorSetLayout set_layout; // VK_NULL_HANDLE: none
};

// gh_graphics_create builds the pipeline for target t.
VkResult gh_graphics_create(struct gh_vk *ctx, const struct gh_target *t,
			    const struct gh_graphics_spec *spec, struct gh_graphics *out);

// gh_graphics_destroy frees the pipeline; safe on a zeroed one.
void gh_graphics_destroy(struct gh_vk *ctx, struct gh_graphics *g);

// gh_record_readback copies img (in TRANSFER_SRC_OPTIMAL) into buf, tightly
// packed, and makes the copy visible to the host.
void gh_record_readback(struct gh_vk *ctx, VkCommandBuffer cmd, const struct gh_image *img,
			const struct gh_buffer *buf);

// gh_texture is a sampled image with a nearest-filtered, edge-clamped sampler
// and the descriptor set (set 0, binding 0, combined image sampler, fragment
// stage) a gh_graphics pipeline samples it through.
struct gh_texture {
	struct gh_image image;
	VkSampler sampler;
	VkDescriptorSetLayout set_layout;
	VkDescriptorPool pool;
	VkDescriptorSet set;
};

// gh_texture_create uploads width x height RGBA8 pixels (tightly packed)
// through a staging buffer, leaves the image SHADER_READ_ONLY, and makes the
// sampler and the descriptor set.
VkResult gh_texture_create(struct gh_vk *ctx, uint32_t width, uint32_t height, const uint8_t *rgba,
			   struct gh_texture *out);

// gh_texture_create_as is the same for four-byte pixels of another format
// (B8G8R8A8: a canvas's words as they lie in memory).
VkResult gh_texture_create_as(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
			      const uint8_t *pixels, struct gh_texture *out);

// gh_texture_create_filtered is the same with the sampler's filter chosen
// (VK_FILTER_LINEAR: a small picture stretched smoothly over a large shape).
VkResult gh_texture_create_filtered(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
				    VkFilter filter, const uint8_t *pixels, struct gh_texture *out);

// gh_texture_import makes a texture of memory that is somebody's (a dma-buf
// descriptor, laid out as `at` says): nothing is uploaded, and a shader reads
// what the memory holds when it runs. Extensions as for gh_image_import.
VkResult gh_texture_import(struct gh_vk *ctx, int dmabuf, const struct gh_layout *at, VkFormat format,
			   VkFilter filter, struct gh_texture *out);

// gh_part is a part of a texture and where its pixels start in a staging
// buffer (rows tightly packed).
struct gh_part {
	VkDeviceSize offset;
	uint32_t x, y, width, height;
};

// gh_record_texture_update records, into a command buffer the caller is
// recording outside any render pass, the upload of a part of a texture that
// shaders read: its pixels are taken from staging (TRANSFER_SRC usage,
// filled and flushed by the caller before the commands run) and the texture
// is readable again after. The caller checks that the part lies inside.
void gh_record_texture_update(struct gh_vk *ctx, VkCommandBuffer cmd, const struct gh_texture *t,
			      const struct gh_buffer *staging, const struct gh_part *part);

// gh_texture_destroy frees the texture; safe on a zeroed one.
void gh_texture_destroy(struct gh_vk *ctx, struct gh_texture *t);

// gh_scene is one picture of 32-bit pixels: the image it is drawn into, the
// pipeline that draws it, and the buffer it is read back to (tightly packed).
// The caller sets clear, vertices and set between create and render.
struct gh_scene {
	struct gh_image image;
	struct gh_target target;
	struct gh_graphics pipe;
	struct gh_buffer readback;
	VkClearColorValue clear;
	uint32_t vertices;    // drawn in one call, from gl_VertexIndex
	VkDescriptorSet set;  // set 0, or VK_NULL_HANDLE
};

// gh_scene_create makes a width x height scene in format, drawn by spec.
VkResult gh_scene_create(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format,
			 const struct gh_graphics_spec *spec, struct gh_scene *out);

// gh_scene_render draws the scene once and waits until its pixels are in
// s->readback.map, for at most timeout_ms (VK_TIMEOUT: see gh_submit_once).
VkResult gh_scene_render(struct gh_vk *ctx, struct gh_scene *s, uint32_t timeout_ms);

// gh_scene_destroy frees the scene; safe on a zeroed one.
void gh_scene_destroy(struct gh_vk *ctx, struct gh_scene *s);

// ── Output and measurement (no Vulkan) ──────────────────────────────────

// gh_ppm_write writes width x height RGBA8 pixels (row_bytes apart) as a binary
// PPM (P6, alpha dropped). Returns 0, or -1 with errno set by stdio.
int gh_ppm_write(FILE *out, uint32_t width, uint32_t height, size_t row_bytes,
		 const uint8_t *rgba);

// gh_ppm_save is gh_ppm_write to a file at path, created or replaced.
int gh_ppm_save(const char *path, uint32_t width, uint32_t height,
		size_t row_bytes, const uint8_t *rgba);

// GH_FNV_OFFSET is the FNV-1a 64-bit offset basis: the seed of a new checksum.
#define GH_FNV_OFFSET 0xcbf29ce484222325ULL

// gh_fnv1a64 continues an FNV-1a 64-bit hash over len bytes from seed.
uint64_t gh_fnv1a64(uint64_t seed, const void *data, size_t len);

// gh_image_checksum hashes an image's pixels row by row, skipping the padding
// between row_bytes and width * bytes_per_pixel, so two images with the same
// pixels and different pitches agree. Width, height and bytes_per_pixel are
// hashed first. With NULL pixels or row_bytes shorter than a row, only that
// shape is hashed: the result then differs from any real image's checksum.
uint64_t gh_image_checksum(uint32_t width, uint32_t height,
			   uint32_t bytes_per_pixel, size_t row_bytes,
			   const uint8_t *pixels);

// gh_checksum_hex writes a checksum as 16 lowercase hex digits and a NUL.
void gh_checksum_hex(uint64_t sum, char out[17]);

// gh_result is one ladder test's outcome, as the runner (plan A7.10) reads it.
struct gh_result {
	const char *test;     // "T1" .. "T7"
	int pass;             // 1 pass, 0 fail
	int skipped;          // 1 when there was no device to run on (exit 77)
	uint64_t checksum;    // 0 when the test has no image or buffer to hash
	double ms;            // the measured part's time (T7 reports its blur)
	const char *device;   // VkPhysicalDeviceProperties.deviceName, or ""
	const char *detail;   // one line on failure, or ""
};

// gh_result_write writes r as one JSON object on one line, strings escaped
// (quote, backslash and control characters). Returns 0, or -1 from stdio.
int gh_result_write(FILE *out, const struct gh_result *r);

// gh_now_ms is the monotonic clock in milliseconds (fractional).
double gh_now_ms(void);

// gh_elapsed_ms is the milliseconds from start (a gh_now_ms value) to now.
double gh_elapsed_ms(double start);

#ifdef __cplusplus
}
#endif

#endif
