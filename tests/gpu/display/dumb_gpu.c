// SPDX-License-Identifier: MIT
//
// E2.8: a dumb buffer drawn into by the GPU. A dumb buffer is made on the
// display card, shared as a dma-buf (PRIME), imported into Vulkan
// (VK_EXT_external_memory_dma_buf) and filled by the GPU (vkCmdFillBuffer, two
// halves, two values); the CPU then reads it through the card's own mapping.
// Every word is checked. The same binary runs on the Linux oracle (vkms and
// powervr) and on minikern (card1 and renderD128).
//
// Prints one line: "dumb_gpu: pass" or "dumb_gpu: FAIL <why>"; exits 0 on pass.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "harness.h"

#define SIDE 256u
#define FIRST 0x00ff8040u
#define SECOND 0x40c0ff00u
#define POISON 0xdeadbeefu
#define SLACK 16384u /* a buffer's requirements may pad its size: the VkBuffer is this much smaller */

struct create_dumb {
	uint32_t height, width, bpp, flags, handle, pitch;
	uint64_t size;
};
struct map_dumb {
	uint32_t handle, pad;
	uint64_t offset;
};
struct prime {
	uint32_t handle, flags;
	int32_t fd;
};
struct card_res {
	uint64_t ptrs[4];
	uint32_t counts[4], limits[4];
};
#define CREATE_DUMB _IOWR('d', 0xb2, struct create_dumb)
#define MAP_DUMB _IOWR('d', 0xb3, struct map_dumb)
#define PRIME_TO_FD _IOWR('d', 0x2d, struct prime)
#define GETRESOURCES _IOWR('d', 0xa0, struct card_res)

// dumb is the buffer on the card: its descriptor, mapping and dma-buf.
struct dumb {
	int card;
	uint32_t *map;
	uint64_t size;
	int dmabuf;
};

static int fail(const char *why)
{
	printf("dumb_gpu: FAIL %s (errno %d)\n", why, errno);
	return 1;
}

// open_display opens the first card that has display resources.
static int open_display(void)
{
	char name[32];
	struct card_res r;
	for (int i = 0; i < 8; i++) {
		int fd;
		snprintf(name, sizeof name, "/dev/dri/card%d", i);
		memset(&r, 0, sizeof r);
		fd = open(name, O_RDWR | O_CLOEXEC);
		if (fd >= 0 && ioctl(fd, GETRESOURCES, &r) == 0)
			return fd;
		if (fd >= 0)
			close(fd);
	}
	return -1;
}

// make_dumb makes, maps, poisons and shares a SIDE x SIDE buffer.
static int make_dumb(struct dumb *d)
{
	struct create_dumb c = {.height = SIDE, .width = SIDE, .bpp = 32};
	struct map_dumb m = {0};
	struct prime p = {.flags = O_CLOEXEC | O_RDWR};
	if ((d->card = open_display()) < 0 || ioctl(d->card, CREATE_DUMB, &c) != 0)
		return -1;
	m.handle = p.handle = c.handle;
	if (ioctl(d->card, MAP_DUMB, &m) != 0 || ioctl(d->card, PRIME_TO_FD, &p) != 0)
		return -1;
	d->size = c.size;
	d->dmabuf = p.fd;
	d->map = mmap(NULL, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, d->card, (off_t)m.offset);
	if (d->map == MAP_FAILED)
		return -1;
	for (uint64_t i = 0; i < d->size / 4u; i++)
		d->map[i] = POISON;
	return 0;
}

// step names what was being done when the GPU side failed.
static const char *step = "";

// vk is what the GPU side holds.
struct vk {
	struct gh_vk ctx;
	VkBuffer buffer;
	VkDeviceMemory memory;
	VkDeviceSize size;
};

static VkResult open_vulkan(struct vk *v)
{
	static const char *const extensions[] = {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf"};
	struct gh_vk_options opts = {.application = "dumb_gpu", .device_extensions = extensions,
				     .device_extension_count = 2};
	gh_vk_options_from_env(&opts);
	return gh_vk_open(&v->ctx, &opts, stderr);
}

// make_buffer makes a transfer buffer that may hold dma-buf memory.
static VkResult make_buffer(struct vk *v)
{
	VkExternalMemoryBufferCreateInfo external = {
		.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
		.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
	VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &external,
				   .size = v->size, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
				   .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
	return v->ctx.fn.vkCreateBuffer(v->ctx.device, &info, NULL, &v->buffer);
}

// memory_type picks a type the buffer and the dma-buf both allow, or -1.
static int memory_type(struct vk *v, int fd, VkMemoryRequirements *req)
{
	PFN_vkGetMemoryFdPropertiesKHR props_of =
		(PFN_vkGetMemoryFdPropertiesKHR)v->ctx.fn.vkGetDeviceProcAddr(v->ctx.device, "vkGetMemoryFdPropertiesKHR");
	VkMemoryFdPropertiesKHR props = {.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
	v->ctx.fn.vkGetBufferMemoryRequirements(v->ctx.device, v->buffer, req);
	VkResult r = props_of == NULL ? VK_ERROR_EXTENSION_NOT_PRESENT
				      : props_of(v->ctx.device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &props);
	if (r != VK_SUCCESS) {
		fprintf(stderr, "dumb_gpu: vkGetMemoryFdPropertiesKHR: %s\n", gh_vk_result_name(r));
		step = "the dma-buf's properties";
		return -1;
	}
	step = "a memory type both allow";
	fprintf(stderr, "dumb_gpu: buffer allows types %#x, the dma-buf %#x, size %llu\n", req->memoryTypeBits,
		props.memoryTypeBits, (unsigned long long)req->size);
	return gh_find_memory_type(&v->ctx.memory, req->memoryTypeBits & props.memoryTypeBits, 0);
}

// import_dmabuf gives the buffer the dumb buffer's memory. The descriptor
// given to Vulkan is a copy: an import that succeeds takes it.
static VkResult import_dmabuf(struct vk *v, int dmabuf)
{
	VkMemoryRequirements req;
	int type = memory_type(v, dmabuf, &req);
	VkImportMemoryFdInfoKHR import = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
					  .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
					  .fd = dup(dmabuf)};
	VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &import,
				      .allocationSize = req.size, .memoryTypeIndex = (uint32_t)type};
	VkResult r;
	if (type < 0 || import.fd < 0)
		return VK_ERROR_INVALID_EXTERNAL_HANDLE;
	step = "vkAllocateMemory importing the dma-buf";
	r = v->ctx.fn.vkAllocateMemory(v->ctx.device, &alloc, NULL, &v->memory);
	if (r != VK_SUCCESS) {
		close(import.fd);
		return r;
	}
	return v->ctx.fn.vkBindBufferMemory(v->ctx.device, v->buffer, v->memory, 0);
}

// record fills the two halves, then makes the writes visible to the host.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	const struct vk *v = user;
	VkMemoryBarrier done = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
				.dstAccessMask = VK_ACCESS_HOST_READ_BIT};
	ctx->fn.vkCmdFillBuffer(cmd, v->buffer, 0, v->size / 2u, FIRST);
	ctx->fn.vkCmdFillBuffer(cmd, v->buffer, v->size / 2u, v->size / 2u, SECOND);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &done, 0,
				     NULL, 0, NULL);
}

// count_bad counts the words the GPU did not write as asked: the filled
// part in its two values, and past it the poison, untouched.
static uint64_t count_bad(const struct dumb *d, VkDeviceSize filled)
{
	uint64_t bad = 0, words = filled / 4u;
	for (uint64_t i = 0; i < d->size / 4u; i++)
		bad += d->map[i] != (i >= words ? POISON : i < words / 2u ? FIRST : SECOND);
	return bad;
}

int main(void)
{
	struct dumb d = {.card = -1, .dmabuf = -1};
	struct vk v = {0};
	VkResult r;
	uint64_t bad;
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (make_dumb(&d) != 0)
		return fail("making, mapping or sharing the dumb buffer");
	v.size = (d.size - SLACK) & ~(VkDeviceSize)7u;
	if ((r = open_vulkan(&v)) != VK_SUCCESS)
		return fail(gh_vk_result_name(r));
	if ((r = make_buffer(&v)) != VK_SUCCESS || (r = import_dmabuf(&v, d.dmabuf)) != VK_SUCCESS) {
		fprintf(stderr, "dumb_gpu: at %s\n", step);
		return fail(gh_vk_result_name(r));
	}
	if ((r = gh_submit_once(&v.ctx, record, &v, 10000)) != VK_SUCCESS)
		return fail(gh_vk_result_name(r));
	bad = count_bad(&d, v.size);
	printf("dumb_gpu: %s: %llu words filled by the GPU, %llu after them untouched, %llu wrong (%s)\n",
	       bad == 0 ? "pass" : "FAIL", (unsigned long long)(v.size / 4u),
	       (unsigned long long)((d.size - v.size) / 4u), (unsigned long long)bad, v.ctx.properties.deviceName);
	return bad == 0 ? 0 : 1;
}
