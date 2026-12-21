#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "screen.h"

/* minikern's own requests and shapes (kernel/src/core/fbinfo.h). */
#define MINIKERN_FBIO_DIRTY 0x40104640u
#define MINIKERN_FBIO_OVERLAY 0x40204641u
#define FB_OVERLAY_BYTES ((size_t)4 * 1024u * 1024u)
#define FB_OVERLAY_MMAP_OFFSET 0x40000000u

struct fb_dirty {
    uint32_t x, y, width, height;
};

struct fb_overlay {
    uint32_t offset, stride, width, height;
    uint32_t x, y, out_width, out_height;
};

static int map_frame(struct screen *s) {
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    void *p;
    if (ioctl(s->fd, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(s->fd, FBIOGET_FSCREENINFO, &fix) != 0) {
        return -1;
    }
    if (var.bits_per_pixel != 32) {
        errno = ENOTSUP;
        return -1;
    }
    s->fb_bytes = (size_t)fix.line_length * var.yres;
    p = mmap(NULL, s->fb_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, s->fd, 0);
    if (p == MAP_FAILED) {
        return -1;
    }
    s->fb = (struct canvas){p, (int32_t)var.xres, (int32_t)var.yres, (int32_t)(fix.line_length / 4u)};
    return 0;
}

/* The overlay area, for the cursor; without it there is simply no cursor. */
static void map_overlay(struct screen *s) {
    void *p = mmap(NULL, FB_OVERLAY_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, s->fd, FB_OVERLAY_MMAP_OFFSET);
    s->overlay = p == MAP_FAILED ? NULL : p;
}

int screen_open(struct screen *s, const char *path) {
    memset(s, 0, sizeof *s);
    s->fd = open(path, O_RDWR | O_CLOEXEC);
    if (s->fd < 0 || map_frame(s) != 0) {
        int saved = errno;
        screen_close(s);
        errno = saved;
        return -1;
    }
    map_overlay(s);
    return 0;
}

void screen_close(struct screen *s) {
    if (s->cursor_shown) {
        struct fb_overlay none = {0};
        (void)ioctl(s->fd, MINIKERN_FBIO_OVERLAY, &none);
    }
    if (s->overlay != NULL) {
        munmap(s->overlay, FB_OVERLAY_BYTES);
    }
    if (s->fb.px != NULL) {
        munmap(s->fb.px, s->fb_bytes);
    }
    if (s->fd >= 0) {
        close(s->fd);
    }
    s->fd = -1;
}

void screen_show(struct screen *s, const struct canvas *back, struct canvas_rect r) {
    struct fb_dirty d;
    r = canvas_clip(&s->fb, r);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        memcpy(s->fb.px + (size_t)y * (size_t)s->fb.stride + (size_t)r.x,
               back->px + (size_t)y * (size_t)back->stride + (size_t)r.x, (size_t)r.w * 4u);
    }
    d = (struct fb_dirty){(uint32_t)r.x, (uint32_t)r.y, (uint32_t)r.w, (uint32_t)r.h};
    (void)ioctl(s->fd, MINIKERN_FBIO_DIRTY, &d);
}

void screen_cursor_picture(struct screen *s, const uint32_t *picture) {
    if (s->overlay != NULL) {
        memcpy(s->overlay, picture, (size_t)SCREEN_CURSOR_SIDE * SCREEN_CURSOR_SIDE * 4u);
    }
}

/* The plane must lie wholly on the screen, so near an edge the picture stops
 * there and the tip is moved no further. */
void screen_cursor_at(struct screen *s, int32_t x, int32_t y) {
    struct fb_overlay o = {0, SCREEN_CURSOR_SIDE * 4u, SCREEN_CURSOR_SIDE, SCREEN_CURSOR_SIDE, 0, 0,
                           SCREEN_CURSOR_SIDE, SCREEN_CURSOR_SIDE};
    if (s->overlay == NULL) {
        return;
    }
    x = x < 0 ? 0 : x > s->fb.width - SCREEN_CURSOR_SIDE ? s->fb.width - SCREEN_CURSOR_SIDE : x;
    y = y < 0 ? 0 : y > s->fb.height - SCREEN_CURSOR_SIDE ? s->fb.height - SCREEN_CURSOR_SIDE : y;
    if (s->cursor_shown && x == s->cursor_x && y == s->cursor_y) {
        return; /* where it is: no request */
    }
    o.x = (uint32_t)x, o.y = (uint32_t)y;
    s->cursor_x = x, s->cursor_y = y;
    s->cursor_shown = ioctl(s->fd, MINIKERN_FBIO_OVERLAY, &o) == 0;
}
