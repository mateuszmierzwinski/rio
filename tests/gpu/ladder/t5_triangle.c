// SPDX-License-Identifier: MIT
//
// T5 (plan A7.7, D2.5): an offscreen triangle, read back. Rendered ten times
// in one run; every render must give the same checksum (the plan's "stable
// across 10 runs"), the corner must keep the clear colour and the centre must
// be covered by the triangle, so a blank or garbage image cannot pass as
// "stable". RIO_GPU_OUT=<dir> also writes the image as <dir>/t5.ppm.
#include "ladder.h"
#include "tests/gpu/shaders/triangle_frag.h"
#include "tests/gpu/shaders/triangle_vert.h"

#define T5_SIZE 256u
#define T5_RUNS 10

// setup makes the scene: three built-in vertices over dark grey.
static VkResult setup(struct gh_vk *ctx, struct gh_scene *s)
{
	const struct gh_graphics_spec spec = {triangle_vert_spv, triangle_vert_spv_size,
					      triangle_frag_spv, triangle_frag_spv_size, 0, VK_NULL_HANDLE};
	VkResult r = gh_scene_create(ctx, T5_SIZE, T5_SIZE, VK_FORMAT_R8G8B8A8_UNORM, &spec, s);

	s->clear = (VkClearColorValue){.float32 = {0.1f, 0.1f, 0.1f, 1.0f}};
	s->vertices = 3;
	return r;
}

// looks_right checks the corner is the clear colour (26 = 0.1 * 255,
// rounded) and the centre is not: the triangle covers it.
static const char *looks_right(const uint8_t *px)
{
	const uint8_t *corner = px;
	const uint8_t *centre = px + ((T5_SIZE / 2u) * T5_SIZE + T5_SIZE / 2u) * 4u;

	if (corner[0] != 26 || corner[1] != 26 || corner[2] != 26 || corner[3] != 255)
		return "corner pixel is not the clear colour";
	if (centre[0] == 26 && centre[1] == 26 && centre[2] == 26)
		return "centre pixel was not drawn";
	return "";
}

// body runs T5 and frees everything.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct gh_scene s;
	VkResult r = setup(ctx, &s);
	int pass = 0;

	if (r != VK_SUCCESS) {
		*detail = gh_vk_result_name(r);
	} else if (gh_ladder_stable_renders(ctx, &s, T5_RUNS, checksum, detail)) {
		*detail = looks_right(s.readback.map);
		gh_ladder_save(&s, "t5");
		pass = (*detail)[0] == '\0';
	}
	gh_scene_destroy(ctx, &s);
	return pass;
}

int main(void)
{
	return gh_ladder_main("T5", body);
}
