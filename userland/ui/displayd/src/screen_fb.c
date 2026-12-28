#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "cursor.h"
#include "screen.h"

/* minikern's own requests and shapes (kernel/src/core/fbinfo.h). */
#define MINIKERN_FBIO_DIRTY 0x40104640u
#define MINIKERN_FBIO_OVERLAY 0x40204641u
#define FB_OVERLAY_BYTES ((size_t)4 * 1024u * 1024u)
#define FB_OVERLAY_MMAP_OFFSET 0x40000000u
#define FB_OVERLAY_ALIGN 128u
#define MINIKERN_FBIO_CURSOR_IMAGE 0x50004642u
#define MINIKERN_FBIO_CURSOR_MOVE 0x400c4643u

struct fb_cursor_move {
    int32_t x, y;
    uint32_t visible;
};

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
    bool no_cursor_plane = s->no_cursor_plane;
    memset(s, 0, sizeof *s);
    s->no_cursor_plane = no_cursor_plane;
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

#define SHOW_BAND 32 /* rows copied and told to the display at a time */

/* From the top, a band of rows at a time, each told to the display as it is copied (the kernel
 * writes it out of the caches then): the copy reaches the display row by row and keeps ahead of
 * the beam when it begins above it (beam.h). Copied whole and told at the end, the rows would all
 * arrive at once, wherever the beam was by then. */
void screen_show(struct screen *s, const struct canvas *back, struct canvas_rect r) {
    r = canvas_clip(&s->fb, r);
    for (int32_t top = r.y; top < r.y + r.h; top += SHOW_BAND) {
        int32_t rows = r.y + r.h - top < SHOW_BAND ? r.y + r.h - top : SHOW_BAND;
        struct fb_dirty d = {(uint32_t)r.x, (uint32_t)top, (uint32_t)r.w, (uint32_t)rows};
        for (int32_t y = top; y < top + rows; y++) {
            memcpy(s->fb.px + (size_t)y * (size_t)s->fb.stride + (size_t)r.x,
                   back->px + (size_t)y * (size_t)back->stride + (size_t)r.x, (size_t)r.w * 4u);
        }
        (void)ioctl(s->fd, MINIKERN_FBIO_DIRTY, &d);
    }
}

void screen_told_all(struct screen *s) {
    struct fb_dirty d = {0, 0, (uint32_t)s->fb.width, (uint32_t)s->fb.height};
    (void)ioctl(s->fd, MINIKERN_FBIO_DIRTY, &d);
}

void screen_cursor_picture(struct screen *s, const uint32_t *picture, int32_t tip_x, int32_t tip_y) {
    s->tip_x = tip_x, s->tip_y = tip_y;
    s->cursor_shown = false; /* a new picture is placed again, also where the old one was */
    s->cursor_plane = !s->no_cursor_plane && ioctl(s->fd, MINIKERN_FBIO_CURSOR_IMAGE, picture) == 0;
    if (!s->cursor_plane && s->overlay != NULL) {
        memcpy(s->overlay, picture, (size_t)SCREEN_CURSOR_SIDE * SCREEN_CURSOR_SIDE * 4u);
    }
}

/* On the cursor plane: three register writes in the kernel, nothing drawn. */
static void cursor_plane_at(struct screen *s, int32_t x, int32_t y) {
    struct fb_cursor_move m = {x, y, 1};
    if (s->cursor_shown && x == s->cursor_x && y == s->cursor_y) {
        return;
    }
    s->cursor_shown = ioctl(s->fd, MINIKERN_FBIO_CURSOR_MOVE, &m) == 0;
    s->cursor_x = x, s->cursor_y = y;
}

/* The plane must lie wholly on the screen, so near an edge the picture stops
 * there and the tip is moved no further. */
void screen_cursor_at(struct screen *s, int32_t x, int32_t y) {
    struct fb_overlay o = {0, SCREEN_CURSOR_SIDE * 4u, SCREEN_CURSOR_SIDE, SCREEN_CURSOR_SIDE, 0, 0,
                           SCREEN_CURSOR_SIDE, SCREEN_CURSOR_SIDE};
    x = x > s->tip_x ? x - s->tip_x : 0, y = y > s->tip_y ? y - s->tip_y : 0; /* the tip on the pointer */
    if (s->cursor_plane) {
        cursor_plane_at(s, x, y);
        return;
    }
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

/* ── a window on the overlay plane (plan E4.7) ─────────────────────────────── */

static bool show_overlay_at(struct screen *s, int32_t x, int32_t y) {
    struct fb_overlay o = {0, s->overlay_stride, s->overlay_w, s->overlay_h, (uint32_t)x, (uint32_t)y,
                           s->overlay_w, s->overlay_h};
    if (x < 0 || y < 0 || x + (int32_t)s->overlay_w > s->fb.width || y + (int32_t)s->overlay_h > s->fb.height) {
        return false; /* the plane must lie wholly on the screen */
    }
    return ioctl(s->fd, MINIKERN_FBIO_OVERLAY, &o) == 0;
}

bool screen_lift(struct screen *s, const struct canvas *from, struct canvas_rect r, int32_t x, int32_t y) {
    uint32_t stride = ((uint32_t)r.w * 4u + FB_OVERLAY_ALIGN - 1u) / FB_OVERLAY_ALIGN * FB_OVERLAY_ALIGN;
    if (s->overlay == NULL || !s->cursor_plane || r.w <= 0 || r.h <= 0 ||
        (size_t)stride * (size_t)r.h > FB_OVERLAY_BYTES) {
        return false;
    }
    for (int32_t row = 0; row < r.h; row++) {
        memcpy((uint8_t *)s->overlay + (size_t)row * stride,
               from->px + (size_t)(r.y + row) * (size_t)from->stride + (size_t)r.x, (size_t)r.w * 4u);
    }
    s->overlay_w = (uint32_t)r.w, s->overlay_h = (uint32_t)r.h, s->overlay_stride = stride;
    s->overlay_shown = show_overlay_at(s, x, y);
    return s->overlay_shown;
}

bool screen_lift_move(struct screen *s, int32_t x, int32_t y) {
    return s->overlay_shown && show_overlay_at(s, x, y);
}

void screen_lift_drop(struct screen *s) {
    struct fb_overlay none = {0};
    if (s->overlay_shown) {
        (void)ioctl(s->fd, MINIKERN_FBIO_OVERLAY, &none);
        s->overlay_shown = false;
    }
}
