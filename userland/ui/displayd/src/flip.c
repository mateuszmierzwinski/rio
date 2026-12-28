#include "flip.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define CARD "/dev/dri/card1"

struct modeinfo {
    uint32_t clock;
    uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
    uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
    uint32_t vrefresh, flags, type;
    char name[32];
};
struct card_res {
    uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
    uint32_t count_fbs, count_crtcs, count_connectors, count_encoders;
    uint32_t min_width, max_width, min_height, max_height;
};
struct crtc {
    uint64_t set_connectors_ptr;
    uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
    struct modeinfo mode;
};
struct create_dumb {
    uint32_t height, width, bpp, flags, handle, pitch;
    uint64_t size;
};
struct map_dumb {
    uint32_t handle, pad;
    uint64_t offset;
};
struct fb_cmd {
    uint32_t fb_id, width, height, pitch, bpp, depth, handle;
};
struct prime {
    uint32_t handle, flags;
    int32_t fd;
};
struct page_flip {
    uint32_t crtc_id, fb_id, flags, reserved;
    uint64_t user_data;
};
struct vblank_event {
    uint32_t type, length;
    uint64_t user_data;
    uint32_t tv_sec, tv_usec, sequence, crtc_id;
};

_Static_assert(sizeof(struct modeinfo) == 68, "drm_mode_modeinfo");
_Static_assert(sizeof(struct card_res) == 64, "drm_mode_card_res");
_Static_assert(sizeof(struct crtc) == 104, "drm_mode_crtc");
_Static_assert(sizeof(struct create_dumb) == 32, "drm_mode_create_dumb");
_Static_assert(sizeof(struct fb_cmd) == 28, "drm_mode_fb_cmd");
_Static_assert(sizeof(struct page_flip) == 24, "drm_mode_crtc_page_flip");
_Static_assert(sizeof(struct vblank_event) == 32, "drm_event_vblank");

#define GETRESOURCES _IOWR('d', 0xa0, struct card_res)
#define GETCRTC _IOWR('d', 0xa1, struct crtc)
#define SETCRTC _IOWR('d', 0xa2, struct crtc)
#define ADDFB _IOWR('d', 0xae, struct fb_cmd)
#define RMFB _IOWR('d', 0xaf, uint32_t)
#define PAGE_FLIP _IOWR('d', 0xb0, struct page_flip)
#define CREATE_DUMB _IOWR('d', 0xb2, struct create_dumb)
#define MAP_DUMB _IOWR('d', 0xb3, struct map_dumb)
#define DESTROY_DUMB _IOWR('d', 0xb4, uint32_t)
#define PRIME_TO_FD _IOWR('d', 0x2d, struct prime)
#define FLIP_EVENT 1u /* DRM_MODE_PAGE_FLIP_EVENT */

static bool refused(const char *step) {
    fprintf(stderr, "displayd: no flips: %s (%s)\n", step, strerror(errno));
    return false;
}

/* The card's first CRTC and first connector: it has one of each. */
static bool find_the_output(struct flip *f) {
    struct card_res r = {.crtc_id_ptr = (uint64_t)(uintptr_t)&f->crtc, .count_crtcs = 1,
                         .connector_id_ptr = (uint64_t)(uintptr_t)&f->connector, .count_connectors = 1};
    return ioctl(f->card, GETRESOURCES, &r) == 0 && f->crtc != 0 && f->connector != 0;
}

/* One buffer of the card's: memory the display reads and the GPU draws into, a framebuffer of it,
 * its descriptor for the GPU, and a mapping for the few times a processor looks. */
static bool make_buffer(struct flip *f, struct flip_buffer *b) {
    struct create_dumb c = {.height = (uint32_t)f->height, .width = (uint32_t)f->width, .bpp = 32};
    struct map_dumb m = {0};
    struct fb_cmd fb = {.width = (uint32_t)f->width, .height = (uint32_t)f->height, .bpp = 32, .depth = 24};
    struct prime p = {.flags = O_CLOEXEC};
    void *map;
    if (ioctl(f->card, CREATE_DUMB, &c) != 0) {
        return refused("a buffer of the display's");
    }
    b->handle = c.handle, f->pitch = c.pitch, f->bytes = c.size;
    fb.pitch = c.pitch, fb.handle = c.handle, m.handle = c.handle, p.handle = c.handle;
    if (ioctl(f->card, ADDFB, &fb) != 0 || ioctl(f->card, PRIME_TO_FD, &p) != 0 || ioctl(f->card, MAP_DUMB, &m) != 0) {
        return refused("its framebuffer, its descriptor or its mapping");
    }
    map = mmap(NULL, (size_t)c.size, PROT_READ | PROT_WRITE, MAP_SHARED, f->card, (off_t)m.offset);
    b->framebuffer = fb.fb_id, b->dmabuf = p.fd, b->map = map == MAP_FAILED ? NULL : map;
    return b->map != NULL || refused("mapping it");
}

/* Buffer `which` on the screen at once, in the mode the card runs: how the first frame gets there
 * (a flip asks for something to flip from). */
static bool show_at_once(struct flip *f, uint32_t which) {
    struct crtc c = {.crtc_id = f->crtc};
    if (ioctl(f->card, GETCRTC, &c) != 0 || c.mode_valid == 0) {
        return refused("the card's mode");
    }
    c.set_connectors_ptr = (uint64_t)(uintptr_t)&f->connector, c.count_connectors = 1;
    c.fb_id = f->buffer[which & 1u].framebuffer, c.x = 0, c.y = 0;
    return ioctl(f->card, SETCRTC, &c) == 0 || refused("showing the first frame");
}

bool flip_open(struct flip *f, int32_t width, int32_t height) {
    *f = (struct flip){.card = open(CARD, O_RDWR | O_CLOEXEC), .width = width, .height = height,
                       .buffer = {{.dmabuf = -1}, {.dmabuf = -1}}};
    if (f->card < 0) {
        return refused(CARD);
    }
    if (!find_the_output(f)) {
        (void)refused("its output");
    } else if (make_buffer(f, &f->buffer[0]) && make_buffer(f, &f->buffer[1])) {
        return true; /* nothing of them is shown until the first frame is drawn (flip_show) */
    }
    flip_close(f);
    return false;
}

bool flip_show(struct flip *f, uint32_t which) {
    struct page_flip p = {.crtc_id = f->crtc, .fb_id = f->buffer[which & 1u].framebuffer, .flags = FLIP_EVENT};
    if (f->card < 0) {
        return false;
    }
    if (!f->shown) {
        f->shown = show_at_once(f, which);
        f->showing = which & 1u;
        return f->shown;
    }
    if (ioctl(f->card, PAGE_FLIP, &p) != 0) {
        return false;
    }
    f->waiting = true, f->asked++, f->showing = which & 1u;
    return true;
}

bool flip_wait(struct flip *f, int milliseconds) {
    struct pollfd p = {.fd = f->card, .events = POLLIN};
    struct vblank_event e;
    if (!f->waiting) {
        return true;
    }
    if (poll(&p, 1, milliseconds) <= 0 || read(f->card, &e, sizeof e) != (ssize_t)sizeof e) {
        f->timed_out++;
        return false;
    }
    f->waiting = false, f->taken++;
    return true;
}

void flip_close(struct flip *f) {
    for (uint32_t i = 0; i < 2u && f->card >= 0; i++) {
        struct flip_buffer *b = &f->buffer[i];
        if (b->map != NULL) {
            munmap(b->map, (size_t)f->bytes);
        }
        if (b->dmabuf >= 0) {
            close(b->dmabuf);
        }
        if (b->framebuffer != 0) {
            (void)ioctl(f->card, RMFB, &b->framebuffer);
        }
        if (b->handle != 0) {
            (void)ioctl(f->card, DESTROY_DUMB, &b->handle);
        }
    }
    if (f->card >= 0) {
        close(f->card);
    }
    *f = (struct flip){.card = -1, .buffer = {{.dmabuf = -1}, {.dmabuf = -1}}};
}
