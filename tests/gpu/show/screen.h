// SPDX-License-Identifier: MIT
//
// A framebuffer device (/dev/fb0) as a place to copy a picture to: Linux's
// fbdev interface, which minikern's framebuffer answers too.
#ifndef RIO_TESTS_GPU_SCREEN_H
#define RIO_TESTS_GPU_SCREEN_H

#include <linux/fb.h>
#include <stddef.h>
#include <stdint.h>

// screen is an open framebuffer, its pixels mapped.
struct screen {
	int fd;
	uint32_t width, height;
	size_t stride;    // bytes from one line's start to the next
	size_t bytes;     // of the mapping
	uint8_t *pixels;  // the first visible line
	void *map;
};

// screen_shape fills s's width, height, stride and bytes from what the device
// says, and returns the byte offset of the first visible line. Returns -1 for
// a device whose pixels are not XRGB8888 (blue in the lowest byte) or whose
// visible lines do not lie inside its memory.
int64_t screen_shape(const struct fb_var_screeninfo *var, const struct fb_fix_screeninfo *fix,
		     struct screen *s);

// screen_open opens and maps the framebuffer at path. Returns NULL, or what
// went wrong, with nothing left open.
const char *screen_open(const char *path, struct screen *s);

// screen_copy puts a picture of the screen's own size, tightly packed
// B8G8R8A8, on the screen. The space after each line's pixels is left alone.
void screen_copy(const struct screen *s, const uint8_t *bgra);

// screen_show tells the device that the whole picture changed. Only minikern
// has such a call, and needs it only while another program uses it.
void screen_show(const struct screen *s);

// screen_close unmaps and closes; the picture stays.
void screen_close(struct screen *s);

#endif
