// SPDX-License-Identifier: MIT
//
// The GPU's first picture on a screen (plan E1.1):
//
//   show [-s /dev/fb0]             draw at the screen's size, copy it there
//   show -p out.ppm [-g 1920x1080] draw, and write a file instead
//
// T5's triangle, so that "-p … -g 256x256" gives T5's own pixels. The CPU
// copies the picture; showing the GPU's memory itself is plan E2. Says how
// long the drawing and the copy took. Exit 0 done, 1 failed, 2 wrong usage,
// 77 no GPU.
#include <stdio.h>
#include <unistd.h>

#include "screen.h"
#include "tests/gpu/harness/harness.h"
#include "tests/gpu/shaders/triangle_frag.h"
#include "tests/gpu/shaders/triangle_vert.h"

#define DRAW_TIMEOUT_MS 10000u
#define SIDE_MAX 4096u  // what the GPU draws into, and the kernel's largest screen

// request is the command line.
struct request {
	const char *screen;
	const char *ppm;  // NULL: to the screen
	uint32_t width, height;
};

static int usage(void)
{
	fprintf(stderr, "usage: show [-s FRAMEBUFFER] | show -p FILE.ppm [-g WIDTHxHEIGHT]\n"
			"Draws a triangle with the GPU and shows it.\n"
			"  -s  the framebuffer device (default /dev/fb0)\n"
			"  -p  write a PPM file instead\n"
			"  -g  the file's size, each side 1 to 4096 (default 1920x1080)\n");
	return 2;
}

// parse fills q; 0 when the command line makes no sense.
static int parse(int argc, char **argv, struct request *q)
{
	char rest;
	int c;

	*q = (struct request){"/dev/fb0", NULL, 1920, 1080};
	while ((c = getopt(argc, argv, "s:p:g:")) != -1) {
		switch (c) {
		case 's': q->screen = optarg; break;
		case 'p': q->ppm = optarg; break;
		case 'g':
			if (sscanf(optarg, "%4ux%4u%c", &q->width, &q->height, &rest) != 2)
				return 0;
			break;
		default: return 0;
		}
	}
	return optind == argc && q->width - 1u < SIDE_MAX && q->height - 1u < SIDE_MAX;
}

// draw makes the scene in format and draws it once.
static VkResult draw(struct gh_vk *ctx, uint32_t width, uint32_t height, VkFormat format, struct gh_scene *s)
{
	const struct gh_graphics_spec spec = {triangle_vert_spv, triangle_vert_spv_size,
					      triangle_frag_spv, triangle_frag_spv_size, 0, VK_NULL_HANDLE};
	VkResult r = gh_scene_create(ctx, width, height, format, &spec, s);
	double start;

	if (r != VK_SUCCESS)
		return r;
	s->clear = (VkClearColorValue){.float32 = {0.1f, 0.1f, 0.1f, 1.0f}};
	s->vertices = 3;
	start = gh_now_ms();
	r = gh_scene_render(ctx, s, DRAW_TIMEOUT_MS);
	if (r == VK_SUCCESS)
		printf("show: %ux%u drawn by %s in %.1f ms\n", width, height, ctx->properties.deviceName,
		       gh_elapsed_ms(start));
	return r;
}

// to_file draws in the file's byte order and writes it. Returns the exit status.
static int to_file(struct gh_vk *ctx, const struct request *q)
{
	struct gh_scene s = {0};
	VkResult r = draw(ctx, q->width, q->height, VK_FORMAT_R8G8B8A8_UNORM, &s);
	int status = 1;

	if (r != VK_SUCCESS) {
		fprintf(stderr, "show: the GPU: %s\n", gh_vk_result_name(r));
	} else if (gh_ppm_save(q->ppm, q->width, q->height, q->width * 4u, s.readback.map) != 0) {
		perror(q->ppm);
	} else {
		printf("show: written to %s\n", q->ppm);
		status = 0;
	}
	gh_scene_destroy(ctx, &s);
	return status;
}

// to_screen draws in the screen's size and byte order and copies it there.
// Returns the exit status.
static int to_screen(struct gh_vk *ctx, const struct request *q)
{
	struct screen screen;
	struct gh_scene s = {0};
	const char *wrong = screen_open(q->screen, &screen);
	VkResult r;

	if (wrong) {
		fprintf(stderr, "show: %s: %s\n", q->screen, wrong);
		return 1;
	}
	r = draw(ctx, screen.width, screen.height, VK_FORMAT_B8G8R8A8_UNORM, &s);
	if (r == VK_SUCCESS) {
		double start = gh_now_ms();

		screen_copy(&screen, s.readback.map);
		screen_show(&screen);
		printf("show: copied to %s in %.1f ms\n", q->screen, gh_elapsed_ms(start));
	} else {
		fprintf(stderr, "show: the GPU: %s\n", gh_vk_result_name(r));
	}
	gh_scene_destroy(ctx, &s);
	screen_close(&screen);
	return r != VK_SUCCESS;
}

int main(int argc, char **argv)
{
	struct gh_vk_options opts = {.application = "show", .need_graphics = 1};
	struct request q;
	struct gh_vk ctx;
	int status;

	if (!parse(argc, argv, &q))
		return usage();
	gh_vk_options_from_env(&opts);
	if (gh_vk_open(&ctx, &opts, stderr) != VK_SUCCESS)
		return 77;
	status = q.ppm ? to_file(&ctx, &q) : to_screen(&ctx, &q);
	gh_vk_close(&ctx);
	return status;
}
