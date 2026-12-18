// SPDX-License-Identifier: MIT
//
// T7 (plan A7.9, D2.7, D3.1): a separable Gaussian blur at 1920x1080 in
// compute (tests/gpu/shaders/blur.comp): a horizontal pass into a scratch
// buffer, then a vertical pass into the output. The shader's arithmetic is
// integer, so the output is checked against a CPU reference pixel for pixel
// and the checksum must be the same on every correct GPU. Ten runs; the
// reported time is the median blur submission (both passes), in ms.
#include <stdlib.h>
#include <string.h>

#include "ladder.h"
#include "tests/gpu/shaders/blur_comp.h"

#define T7_W 1920u
#define T7_H 1080u
#define T7_PIXELS (T7_W * T7_H)
#define T7_RUNS 10
#define T7_GROUP 16u  // blur.comp's local size in x and y

// t7_push is blur.comp's push-constant block.
struct t7_push {
	uint32_t width, height, vertical;
};

// t7 is what one T7 run works on.
struct t7 {
	struct gh_buffer in, mid, out;
	struct gh_compute horizontal, vertical;
};

static const uint32_t taps[9] = {1, 8, 28, 56, 70, 56, 28, 8, 1};

// clampi bounds v to [0, hi].
static int clampi(int v, int hi) { return v < 0 ? 0 : (v > hi ? hi : v); }

// blur_pixel is blur.comp's arithmetic for one pixel of one pass, on the CPU.
static uint32_t blur_pixel(const uint32_t *src, int x, int y, int vertical)
{
	uint32_t acc[4] = {0, 0, 0, 0}, out = 0;

	for (int k = -4; k <= 4; k++) {
		int qx = clampi(vertical ? x : x + k, (int)T7_W - 1);
		int qy = clampi(vertical ? y + k : y, (int)T7_H - 1);
		uint32_t v = src[(uint32_t)qy * T7_W + (uint32_t)qx];

		for (int c = 0; c < 4; c++)
			acc[c] += ((v >> (8 * c)) & 255u) * taps[k + 4];
	}
	for (int c = 0; c < 4; c++)
		out |= ((acc[c] + 128u) >> 8) << (8 * c);
	return out;
}

// reference blurs in into out on the CPU (both passes), via scratch.
static void reference(const uint32_t *in, uint32_t *scratch, uint32_t *out)
{
	for (int y = 0; y < (int)T7_H; y++)
		for (int x = 0; x < (int)T7_W; x++)
			scratch[(uint32_t)y * T7_W + (uint32_t)x] = blur_pixel(in, x, y, 0);
	for (int y = 0; y < (int)T7_H; y++)
		for (int x = 0; x < (int)T7_W; x++)
			out[(uint32_t)y * T7_W + (uint32_t)x] = blur_pixel(scratch, x, y, 1);
}

// pattern is the input: a hash of the pixel index, so neighbours differ and
// a wrong tap, stride or edge shows.
static void pattern(uint32_t *px)
{
	for (uint32_t i = 0; i < T7_PIXELS; i++)
		px[i] = (i * 2654435761u) ^ (i >> 7) * 40503u;
}

// record runs the horizontal pass, orders it before the vertical one, and
// makes the output visible to the host.
static void record(struct gh_vk *ctx, VkCommandBuffer cmd, void *user)
{
	struct t7 *t = user;
	const struct t7_push h = {T7_W, T7_H, 0}, v = {T7_W, T7_H, 1};
	const uint32_t gx = (T7_W + T7_GROUP - 1u) / T7_GROUP, gy = (T7_H + T7_GROUP - 1u) / T7_GROUP;
	VkMemoryBarrier between = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				   .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT};
	VkMemoryBarrier done = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
				.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};

	gh_compute_record(ctx, cmd, &t->horizontal, &h, gx, gy);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
				     0, 1, &between, 0, NULL, 0, NULL);
	gh_compute_record(ctx, cmd, &t->vertical, &v, gx, gy);
	ctx->fn.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
				     0, 1, &done, 0, NULL, 0, NULL);
}

// setup makes the three buffers and the two pipelines (in->mid, mid->out).
static VkResult setup(struct gh_vk *ctx, struct t7 *t)
{
	const struct gh_buffer *hbufs[2] = {&t->in, &t->mid}, *vbufs[2] = {&t->mid, &t->out};
	VkResult r = gh_buffer_create(ctx, T7_PIXELS * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &t->in);

	if (r == VK_SUCCESS)
		r = gh_buffer_create(ctx, T7_PIXELS * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &t->mid);
	if (r == VK_SUCCESS)
		r = gh_buffer_create(ctx, T7_PIXELS * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &t->out);
	if (r == VK_SUCCESS) {
		pattern(t->in.map);
		r = gh_buffer_flush(ctx, &t->in);
	}
	if (r == VK_SUCCESS)
		r = gh_compute_create(ctx, blur_comp_spv, blur_comp_spv_size, sizeof(struct t7_push), hbufs, 2,
				      &t->horizontal);
	if (r == VK_SUCCESS)
		r = gh_compute_create(ctx, blur_comp_spv, blur_comp_spv_size, sizeof(struct t7_push), vbufs, 2,
				      &t->vertical);
	return r;
}

// cmp_double orders doubles for qsort.
static int cmp_double(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

// timed_runs submits the blur T7_RUNS times; times[i] is run i's ms, and every
// run's checksum must equal the first.
static int timed_runs(struct gh_vk *ctx, struct t7 *t, double *times, uint64_t *checksum, const char **detail)
{
	for (int i = 0; i < T7_RUNS; i++) {
		double start = gh_now_ms();
		VkResult r = gh_submit_once(ctx, record, t, GH_SUBMIT_TIMEOUT_MS);
		uint64_t sum;

		times[i] = gh_elapsed_ms(start);
		if (r == VK_SUCCESS)
			r = gh_buffer_invalidate(ctx, &t->out);
		if (r != VK_SUCCESS) {
			*detail = gh_vk_result_name(r);
			return 0;
		}
		sum = gh_fnv1a64(GH_FNV_OFFSET, t->out.map, T7_PIXELS * 4u);
		if (i > 0 && sum != *checksum) {
			*detail = "checksum differs between runs";
			return 0;
		}
		*checksum = sum;
	}
	return 1;
}

// matches_reference compares the GPU's output with the CPU's, pixel by pixel.
static int matches_reference(const struct t7 *t)
{
	uint32_t *scratch = malloc(T7_PIXELS * 4u), *want = malloc(T7_PIXELS * 4u);
	int same = 0;

	if (scratch && want) {
		reference(t->in.map, scratch, want);
		same = memcmp(want, t->out.map, T7_PIXELS * 4u) == 0;
	}
	free(scratch);
	free(want);
	return same;
}

// run measures, checks and reports T7 on a set-up t.
static int run(struct gh_vk *ctx, struct t7 *t, uint64_t *checksum, const char **detail)
{
	double times[T7_RUNS];

	if (!timed_runs(ctx, t, times, checksum, detail))
		return 0;
	qsort(times, T7_RUNS, sizeof times[0], cmp_double);
	gh_ladder_set_ms((times[T7_RUNS / 2 - 1] + times[T7_RUNS / 2]) / 2.0);
	if (!matches_reference(t)) {
		*detail = "output differs from the CPU reference";
		return 0;
	}
	return 1;
}

// body runs T7 and frees everything.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct t7 t = {0};
	VkResult r = setup(ctx, &t);
	int pass = 0;

	if (r == VK_SUCCESS)
		pass = run(ctx, &t, checksum, detail);
	else
		*detail = gh_vk_result_name(r);
	gh_compute_destroy(ctx, &t.vertical);
	gh_compute_destroy(ctx, &t.horizontal);
	gh_buffer_destroy(ctx, &t.out);
	gh_buffer_destroy(ctx, &t.mid);
	gh_buffer_destroy(ctx, &t.in);
	return pass;
}

int main(void)
{
	return gh_ladder_main("T7", body);
}
