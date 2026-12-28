// SPDX-License-Identifier: MIT
//
// The headless Vulkan context of the GPU test ladder (harness.h): the loader
// opened at run time, an instance with no extensions, one device and queue.
#define _POSIX_C_SOURCE 200809L

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"

// GH_MAX_DEVICES bounds the physical devices considered; a machine with more
// (none of the ladder's) has the rest ignored, which says so on err.
#define GH_MAX_DEVICES 16u
// GH_MAX_FAMILIES bounds the queue families read per device.
#define GH_MAX_FAMILIES 32u

// say writes one diagnostic line when the caller gave a stream.
static void say(FILE *err, const char *what, const char *detail)
{
	if (err)
		fprintf(err, "gpu-harness: %s%s%s\n", what, detail ? ": " : "",
			detail ? detail : "");
}

// load_global opens the loader and fetches the three global entry points.
static VkResult load_global(struct gh_vk *ctx, FILE *err)
{
	void *sym;

	ctx->loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!ctx->loader) {
		say(err, "cannot open libvulkan.so.1", dlerror());
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	sym = dlsym(ctx->loader, "vkGetInstanceProcAddr");
	memcpy(&ctx->fn.vkGetInstanceProcAddr, &sym, sizeof sym);
	if (!ctx->fn.vkGetInstanceProcAddr) {
		say(err, "the loader has no vkGetInstanceProcAddr", NULL);
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	ctx->fn.vkCreateInstance = (PFN_vkCreateInstance)
		ctx->fn.vkGetInstanceProcAddr(NULL, "vkCreateInstance");
	ctx->fn.vkEnumerateInstanceVersion = (PFN_vkEnumerateInstanceVersion)
		ctx->fn.vkGetInstanceProcAddr(NULL, "vkEnumerateInstanceVersion");
	return ctx->fn.vkCreateInstance ? VK_SUCCESS
					: VK_ERROR_INITIALIZATION_FAILED;
}

// create_instance makes a Vulkan 1.1 instance with no layers or extensions:
// headless by construction, since no surface extension is enabled.
static VkResult create_instance(struct gh_vk *ctx, const struct gh_vk_options *opts)
{
	const char *application = opts->application;
	VkApplicationInfo app = {
		.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
		.pApplicationName = application ? application : "rio-gpu-test",
		.applicationVersion = 1,
		.pEngineName = "rio-gpu-harness",
		.engineVersion = 1,
		.apiVersion = VK_API_VERSION_1_1,
	};
	VkInstanceCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
		.pApplicationInfo = &app,
		.enabledExtensionCount = opts->instance_extension_count,
		.ppEnabledExtensionNames = opts->instance_extensions,
	};

	return ctx->fn.vkCreateInstance(&info, NULL, &ctx->instance);
}

// load_instance_fns fetches every GH_INSTANCE_FNS entry point; a missing one
// is reported by name and fails the open.
static VkResult load_instance_fns(struct gh_vk *ctx, FILE *err)
{
	PFN_vkGetInstanceProcAddr gipa = ctx->fn.vkGetInstanceProcAddr;

#define GH_LOAD_INSTANCE(name)                                                 \
	ctx->fn.name = (PFN_##name)gipa(ctx->instance, #name);                 \
	if (!ctx->fn.name) {                                                   \
		say(err, "instance entry point missing", #name);               \
		return VK_ERROR_INITIALIZATION_FAILED;                         \
	}
	GH_INSTANCE_FNS(GH_LOAD_INSTANCE)
#undef GH_LOAD_INSTANCE
	return VK_SUCCESS;
}

// load_device_fns fetches every GH_DEVICE_FNS entry point for ctx->device.
static VkResult load_device_fns(struct gh_vk *ctx, FILE *err)
{
	PFN_vkGetDeviceProcAddr gdpa = ctx->fn.vkGetDeviceProcAddr;

#define GH_LOAD_DEVICE(name)                                                   \
	ctx->fn.name = (PFN_##name)gdpa(ctx->device, #name);                   \
	if (!ctx->fn.name) {                                                   \
		say(err, "device entry point missing", #name);                 \
		return VK_ERROR_INITIALIZATION_FAILED;                         \
	}
	GH_DEVICE_FNS(GH_LOAD_DEVICE)
#undef GH_LOAD_DEVICE
	return VK_SUCCESS;
}

// pick_family returns the first queue family of dev with compute (and, when
// need_graphics, graphics), or UINT32_MAX when it has none. flags receives
// the family's capabilities.
static uint32_t pick_family(struct gh_vk *ctx, VkPhysicalDevice dev,
			    int need_graphics, VkQueueFlags *flags)
{
	VkQueueFamilyProperties fam[GH_MAX_FAMILIES];
	uint32_t n = GH_MAX_FAMILIES;
	VkQueueFlags want = VK_QUEUE_COMPUTE_BIT;

	if (need_graphics)
		want |= VK_QUEUE_GRAPHICS_BIT;
	ctx->fn.vkGetPhysicalDeviceQueueFamilyProperties(dev, &n, fam);
	for (uint32_t i = 0; i < n && i < GH_MAX_FAMILIES; i++) {
		if (fam[i].queueCount > 0 && (fam[i].queueFlags & want) == want) {
			*flags = fam[i].queueFlags;
			return i;
		}
	}
	return UINT32_MAX;
}

// device_matches is true when dev is acceptable under opts: the name filter
// (if any) matches and it has a suitable queue family.
static int device_matches(struct gh_vk *ctx, VkPhysicalDevice dev,
			  const struct gh_vk_options *opts)
{
	VkPhysicalDeviceProperties props;
	VkQueueFlags flags = 0;
	uint32_t family;

	ctx->fn.vkGetPhysicalDeviceProperties(dev, &props);
	if (opts->device_name && !strstr(props.deviceName, opts->device_name))
		return 0;
	family = pick_family(ctx, dev, opts->need_graphics, &flags);
	if (family == UINT32_MAX)
		return 0;
	ctx->physical = dev;
	ctx->properties = props;
	ctx->queue_family = family;
	ctx->queue_flags = flags;
	return 1;
}

// pick_device chooses the first physical device device_matches accepts.
static VkResult pick_device(struct gh_vk *ctx, const struct gh_vk_options *opts,
			    FILE *err)
{
	VkPhysicalDevice devs[GH_MAX_DEVICES];
	uint32_t n = GH_MAX_DEVICES;
	VkResult r = ctx->fn.vkEnumeratePhysicalDevices(ctx->instance, &n, devs);

	if (r != VK_SUCCESS && r != VK_INCOMPLETE)
		return r;
	if (r == VK_INCOMPLETE)
		say(err, "more than 16 devices; only the first 16 considered", NULL);
	for (uint32_t i = 0; i < n; i++) {
		if (device_matches(ctx, devs[i], opts)) {
			ctx->fn.vkGetPhysicalDeviceMemoryProperties(
				devs[i], &ctx->memory);
			return VK_SUCCESS;
		}
	}
	say(err, "no device matches", opts->device_name);
	return VK_ERROR_INCOMPATIBLE_DRIVER;
}

// create_device makes the logical device with one queue of the picked family,
// the extensions the options name (none by default) and no features beyond
// the defaults.
// At most this many device extensions with the one for priority beside them.
#define GH_DEVICE_EXTENSIONS_MOST 15u

static VkResult create_device_at(struct gh_vk *ctx, const struct gh_vk_options *opts, int high)
{
	const float priority = 1.0f;
	const char *extensions[GH_DEVICE_EXTENSIONS_MOST + 1u];
	uint32_t count = 0;
	const VkDeviceQueueGlobalPriorityCreateInfoKHR global = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR,
		.globalPriority = VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR,
	};
	VkDeviceQueueCreateInfo queue = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
		.pNext = high ? &global : NULL,
		.queueFamilyIndex = ctx->queue_family,
		.queueCount = 1,
		.pQueuePriorities = &priority,
	};
	VkDeviceCreateInfo info = {
		.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
		.queueCreateInfoCount = 1,
		.pQueueCreateInfos = &queue,
		.ppEnabledExtensionNames = extensions,
	};

	for (; count < opts->device_extension_count && count < GH_DEVICE_EXTENSIONS_MOST; count++)
		extensions[count] = opts->device_extensions[count];
	if (high)
		extensions[count++] = "VK_KHR_global_priority";
	info.enabledExtensionCount = count;
	return ctx->fn.vkCreateDevice(ctx->physical, &info, NULL, &ctx->device);
}

// The device, with its queue at high priority when that is asked and given,
// and at the usual priority when it is refused.
static VkResult create_device(struct gh_vk *ctx, const struct gh_vk_options *opts)
{
	VkResult r = create_device_at(ctx, opts, opts->high_priority);

	if (r != VK_SUCCESS && opts->high_priority)
		r = create_device_at(ctx, opts, 0);
	return r;
}

// open_steps runs the open sequence; the first failure is returned as is.
static VkResult open_steps(struct gh_vk *ctx, const struct gh_vk_options *opts,
			   FILE *err)
{
	VkResult r = load_global(ctx, err);

	if (r == VK_SUCCESS && (r = create_instance(ctx, opts)) != VK_SUCCESS)
		say(err, "vkCreateInstance failed", gh_vk_result_name(r));
	if (r == VK_SUCCESS)
		r = load_instance_fns(ctx, err);
	if (r == VK_SUCCESS)
		r = pick_device(ctx, opts, err);
	if (r == VK_SUCCESS && (r = create_device(ctx, opts)) != VK_SUCCESS)
		say(err, "vkCreateDevice failed", gh_vk_result_name(r));
	if (r == VK_SUCCESS)
		r = load_device_fns(ctx, err);
	return r;
}

VkResult gh_vk_open(struct gh_vk *ctx, const struct gh_vk_options *opts,
		    FILE *err)
{
	static const struct gh_vk_options defaults = {0};
	VkResult r;

	memset(ctx, 0, sizeof *ctx);
	r = open_steps(ctx, opts ? opts : &defaults, err);
	if (r != VK_SUCCESS) {
		gh_vk_close(ctx);
		return r;
	}
	ctx->fn.vkGetDeviceQueue(ctx->device, ctx->queue_family, 0, &ctx->queue);
	return VK_SUCCESS;
}

void gh_vk_close(struct gh_vk *ctx)
{
	if (ctx->device && ctx->fn.vkDestroyDevice)
		ctx->fn.vkDestroyDevice(ctx->device, NULL);
	if (ctx->instance && ctx->fn.vkDestroyInstance)
		ctx->fn.vkDestroyInstance(ctx->instance, NULL);
	if (ctx->loader)
		dlclose(ctx->loader);
	memset(ctx, 0, sizeof *ctx);
}

void gh_vk_options_from_env(struct gh_vk_options *opts)
{
	const char *name = getenv("RIO_VK_DEVICE");

	opts->device_name = (name && *name) ? name : NULL;
}
