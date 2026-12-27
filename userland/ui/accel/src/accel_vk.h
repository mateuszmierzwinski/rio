/* accel_vk — the accelerant's renderer: a draw list (drawlist.h) put on the
 * GPU with Vulkan, into the display's own buffers (plan E2.15).
 *
 * One pipeline, one shader pair: a frame is the list's quads copied into a
 * buffer the vertex shader reads, and one draw per batch. The pictures it is
 * drawn into are the display card's (Mesa's VK_KHR_display swapchain hands
 * out the card's buffers: nothing is copied to show them), or images of its
 * own with `offscreen`, which draws the same on any kernel and as fast as
 * the GPU goes: what a frame costs. */
#ifndef RIO_ACCEL_VK_H
#define RIO_ACCEL_VK_H

#include <stdbool.h>
#include <stdint.h>

#include "drawlist.h"

#define ACCEL_QUADS_MAX 4096u
#define ACCEL_BATCHES_MAX 256u
#define ACCEL_TEXTURES_MAX 192u

struct accel; /* the renderer */

/* Opens Vulkan and the screen (the first display's first mode that works),
 * or `width` x `height` images of its own. NULL when it cannot, the step
 * that failed on stderr. */
struct accel *accel_open(bool offscreen, uint32_t width, uint32_t height);
void accel_close(struct accel *a);

/* The size of what is drawn into. */
void accel_size(const struct accel *a, uint32_t *width, uint32_t *height);

/* A picture for the list's items: `width` x `height` pixels, four bytes each
 * in memory order B, G, R, A (the canvas's 0xAARRGGBB words). Its number,
 * or 0 when there is no room or no memory. */
uint32_t accel_texture(struct accel *a, uint32_t width, uint32_t height, const uint8_t *bgra);

/* A part of a picture uploaded again: the `w` x `h` pixels at (x, y), read
 * from `bgra`, the whole picture's pixels with `stride` bytes a row. The
 * pixels are copied now; the GPU takes them at the start of the next frame,
 * all of a frame's parts in its one command buffer (a part that finds no
 * room makes a frame of its own first). 0, or -1 (no such picture, a part
 * outside it, no memory). */
int accel_texture_update(struct accel *a, uint32_t texture, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                         const uint8_t *bgra, uint32_t stride);

/* A picture given back, once nothing drawn with it is still on its way; its
 * number may be handed out again. */
void accel_texture_free(struct accel *a, uint32_t texture);

/* The picture last drawn, into `bgra` (`stride` bytes a row, the size of
 * accel_size): what a display server shows through a framebuffer of its own,
 * or hands to whoever watches. Offscreen only. 0, or -1. */
int accel_read(struct accel *a, uint8_t *bgra, uint32_t stride);

/* The same for `n` rectangles of it only (x, y, w, h each, inside the
 * picture): the GPU copies out, and the processor reads, no more than they
 * hold. At most ACCEL_READ_PARTS. */
#define ACCEL_READ_PARTS 16u
int accel_read_parts(struct accel *a, uint8_t *bgra, uint32_t stride, const int32_t (*parts)[4], uint32_t n);

/* Where a frame's time went, in milliseconds. */
struct accel_times {
    double waited;  /* for the picture to draw into to be free (the vsync, on a display) */
    double listed;  /* the quads copied and the commands recorded */
    double handed;  /* submitted and presented */
};

/* One frame: cleared to `clear` (0xAARRGGBB), the list drawn, shown. 0, or
 * the VkResult that stopped it. */
int accel_frame(struct accel *a, const struct accel_list *list, uint32_t clear, struct accel_times *times);

/* The picture last drawn, as a PPM file. Offscreen only (a display's
 * picture is the card's): for looking at, and for comparing with the
 * software canvas's. 0, or -1. */
int accel_snapshot(struct accel *a, const char *path);

/* Waits for everything handed to the GPU to be drawn. */
int accel_finish(struct accel *a);

#endif
