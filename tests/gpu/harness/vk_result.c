// SPDX-License-Identifier: MIT
//
// VkResult names for the GPU test ladder's reports (harness.h).
#include <stdio.h>

#include "harness.h"

// gh_result_name is one row of the VkResult name table.
struct gh_result_name {
	VkResult value;
	const char *name;
};

#define GH_RESULT(v) {v, #v}

// results lists every VkResult a test can meet through the harness's calls.
static const struct gh_result_name results[] = {
	GH_RESULT(VK_SUCCESS),
	GH_RESULT(VK_NOT_READY),
	GH_RESULT(VK_TIMEOUT),
	GH_RESULT(VK_EVENT_SET),
	GH_RESULT(VK_EVENT_RESET),
	GH_RESULT(VK_INCOMPLETE),
	GH_RESULT(VK_ERROR_OUT_OF_HOST_MEMORY),
	GH_RESULT(VK_ERROR_OUT_OF_DEVICE_MEMORY),
	GH_RESULT(VK_ERROR_INITIALIZATION_FAILED),
	GH_RESULT(VK_ERROR_DEVICE_LOST),
	GH_RESULT(VK_ERROR_MEMORY_MAP_FAILED),
	GH_RESULT(VK_ERROR_LAYER_NOT_PRESENT),
	GH_RESULT(VK_ERROR_EXTENSION_NOT_PRESENT),
	GH_RESULT(VK_ERROR_FEATURE_NOT_PRESENT),
	GH_RESULT(VK_ERROR_INCOMPATIBLE_DRIVER),
	GH_RESULT(VK_ERROR_TOO_MANY_OBJECTS),
	GH_RESULT(VK_ERROR_FORMAT_NOT_SUPPORTED),
	GH_RESULT(VK_ERROR_FRAGMENTED_POOL),
	GH_RESULT(VK_ERROR_UNKNOWN),
	GH_RESULT(VK_ERROR_OUT_OF_POOL_MEMORY),
	GH_RESULT(VK_ERROR_INVALID_EXTERNAL_HANDLE),
	GH_RESULT(VK_ERROR_FRAGMENTATION),
	GH_RESULT(VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS),
};

const char *gh_vk_result_name(VkResult r)
{
	static _Thread_local char unknown[32];

	for (size_t i = 0; i < sizeof results / sizeof results[0]; i++) {
		if (results[i].value == r)
			return results[i].name;
	}
	snprintf(unknown, sizeof unknown, "VK_RESULT_%d", (int)r);
	return unknown;
}
