// SPDX-License-Identifier: MIT
//
// Unit tests of screen.h over memory: which framebuffers are taken, and where
// the copied pixels land.
#include "screen.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                                                   \
	do {                                                                                          \
		if (!(cond)) {                                                                        \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);       \
			failures++;                                                                   \
		}                                                                                     \
	} while (0)

// a_screen describes 3x2 visible pixels, 16 bytes a line, as minikern does.
static void a_screen(struct fb_var_screeninfo *var, struct fb_fix_screeninfo *fix)
{
	*var = (struct fb_var_screeninfo){.xres = 3, .yres = 2, .bits_per_pixel = 32, .red = {16, 8, 0},
					  .green = {8, 8, 0}, .blue = {0, 8, 0}};
	*fix = (struct fb_fix_screeninfo){.line_length = 16, .smem_len = 64};
}

static void a_plain_screen_is_taken(void)
{
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	struct screen s = {0};

	a_screen(&var, &fix);
	CHECK(screen_shape(&var, &fix, &s) == 0);
	CHECK(s.width == 3 && s.height == 2 && s.stride == 16 && s.bytes == 64);
	var.yoffset = 2;  // the second half of the memory is shown
	CHECK(screen_shape(&var, &fix, &s) == 32);
	var.xoffset = 1;
	CHECK(screen_shape(&var, &fix, &s) == 36);
}

static void other_pixels_are_refused(void)
{
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	struct screen s;

	a_screen(&var, &fix);
	var.bits_per_pixel = 16;
	CHECK(screen_shape(&var, &fix, &s) == -1);
	a_screen(&var, &fix);
	var.red.offset = 0;
	var.blue.offset = 16;
	CHECK(screen_shape(&var, &fix, &s) == -1);
	a_screen(&var, &fix);
	var.green.length = 6;
	CHECK(screen_shape(&var, &fix, &s) == -1);
}

static void lines_outside_the_memory_are_refused(void)
{
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	struct screen s;

	a_screen(&var, &fix);
	var.xres = 5;  // 20 bytes in a line of 16
	CHECK(screen_shape(&var, &fix, &s) == -1);
	a_screen(&var, &fix);
	var.yres = 5;  // 80 bytes in a memory of 64
	CHECK(screen_shape(&var, &fix, &s) == -1);
	a_screen(&var, &fix);
	var.yoffset = 0xffffffffu;  // must not wrap round
	CHECK(screen_shape(&var, &fix, &s) == -1);
	a_screen(&var, &fix);
	var.yres = 0;
	CHECK(screen_shape(&var, &fix, &s) == -1);
}

static void the_copy_leaves_the_rest_of_a_line(void)
{
	uint8_t memory[32], picture[24];
	struct screen s = {.width = 3, .height = 2, .stride = 16, .bytes = sizeof memory, .pixels = memory};

	memset(memory, 0xee, sizeof memory);
	for (int i = 0; i < 24; i++)
		picture[i] = (uint8_t)i;
	screen_copy(&s, picture);
	CHECK(memcmp(memory, picture, 12) == 0);
	CHECK(memcmp(memory + 16, picture + 12, 12) == 0);
	for (int i = 12; i < 16; i++)
		CHECK(memory[i] == 0xee && memory[16 + i] == 0xee);
}

static void what_is_no_framebuffer_is_said(void)
{
	struct screen s;

	CHECK(screen_open("/nonexistent/fb0", &s) != NULL);
	CHECK(screen_open("/dev/null", &s) != NULL);
}

int main(void)
{
	a_plain_screen_is_taken();
	other_pixels_are_refused();
	lines_outside_the_memory_are_refused();
	the_copy_leaves_the_rest_of_a_line();
	what_is_no_framebuffer_is_said();
	if (failures == 0)
		puts("screen_test: all ok");
	return failures != 0;
}
