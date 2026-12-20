// SPDX-License-Identifier: MIT
//
// The framebuffer device (screen.h).
#include "screen.h"

#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

// screen_dirty is the argument of minikern's "these pixels changed"
// (kernel/src/core/fbinfo.h, MINIKERN_FBIO_DIRTY).
struct screen_dirty {
	uint32_t x, y, width, height;
};
#define SCREEN_DIRTY _IOW('F', 0x40, struct screen_dirty)

// is_byte_at says whether a colour is 8 bits wide at bit offset at.
static int is_byte_at(const struct fb_bitfield *f, uint32_t at)
{
	return f->offset == at && f->length == 8 && f->msb_right == 0;
}

int64_t screen_shape(const struct fb_var_screeninfo *var, const struct fb_fix_screeninfo *fix, struct screen *s)
{
	uint64_t first = (uint64_t)var->yoffset * fix->line_length + (uint64_t)var->xoffset * 4u;
	uint64_t line = ((uint64_t)var->xoffset + var->xres) * 4u;
	uint64_t end = ((uint64_t)var->yoffset + var->yres) * fix->line_length;

	if (var->bits_per_pixel != 32 || !is_byte_at(&var->blue, 0) || !is_byte_at(&var->green, 8) ||
	    !is_byte_at(&var->red, 16))
		return -1;
	if (var->xres == 0 || var->yres == 0 || line > fix->line_length || end > fix->smem_len)
		return -1;
	s->width = var->xres;
	s->height = var->yres;
	s->stride = fix->line_length;
	s->bytes = fix->smem_len;
	return (int64_t)first;
}

// map_screen asks the open device for its shape and maps it.
static const char *map_screen(struct screen *s)
{
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	int64_t first;

	if (ioctl(s->fd, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(s->fd, FBIOGET_FSCREENINFO, &fix) != 0)
		return "it is not a framebuffer";
	first = screen_shape(&var, &fix, s);
	if (first < 0)
		return "its pixels are not XRGB8888";
	s->map = mmap(NULL, s->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, s->fd, 0);
	if (s->map == MAP_FAILED)
		return "its memory cannot be mapped";
	s->pixels = (uint8_t *)s->map + first;
	return NULL;
}

const char *screen_open(const char *path, struct screen *s)
{
	const char *wrong;

	memset(s, 0, sizeof *s);
	s->fd = open(path, O_RDWR | O_CLOEXEC);
	if (s->fd < 0)
		return "it cannot be opened";
	wrong = map_screen(s);
	if (wrong)
		close(s->fd);
	return wrong;
}

void screen_copy(const struct screen *s, const uint8_t *bgra)
{
	size_t row = (size_t)s->width * 4u;

	for (uint32_t y = 0; y < s->height; y++)
		memcpy(s->pixels + y * s->stride, bgra + y * row, row);
}

void screen_show(const struct screen *s)
{
	struct screen_dirty all = {0, 0, s->width, s->height};

	(void)ioctl(s->fd, SCREEN_DIRTY, &all);  // refused on Linux, where nothing is needed
}

void screen_close(struct screen *s)
{
	munmap(s->map, s->bytes);
	close(s->fd);
}
