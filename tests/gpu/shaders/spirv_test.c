/* SPDX-License-Identifier: MIT
 *
 * The embedded shaders are well-formed SPIR-V modules: the magic number, a
 * whole number of words, and a version the Vulkan 1.1 target allows (<= 1.3).
 * Run by bazel test; the header comes from double.comp through spirv.bzl. */
#include <stdio.h>

#include "tests/gpu/shaders/double_comp.h"

int main(void)
{
	int bad = 0;

	if (double_comp_spv_size % 4 != 0 || double_comp_spv_size < 20) {
		fprintf(stderr, "size %zu is not a SPIR-V module's\n", double_comp_spv_size);
		bad = 1;
	}
	if (double_comp_spv[0] != 0x07230203u) {
		fprintf(stderr, "magic 0x%08x, want 0x07230203\n", double_comp_spv[0]);
		bad = 1;
	}
	if (double_comp_spv[1] > 0x00010300u) {
		fprintf(stderr, "version 0x%08x is newer than SPIR-V 1.3 (Vulkan 1.1)\n", double_comp_spv[1]);
		bad = 1;
	}
	return bad;
}
