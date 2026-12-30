#include "kernel/jpudev.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/uspace.h"

/* The node's one holder, and the picture of its last write that no read has taken yet. */
static bool held;
static bool waiting;
static uint32_t taken; /* bytes of it the reads have had */
static struct jpu_picture picture;

static int32_t node_open(struct file *f) {
    (void)f;
    if (held) {
        return KERR_BUSY;
    }
    held = true, waiting = false;
    return KERR_OK;
}

static void node_release(struct file *f) {
    (void)f;
    held = waiting = false;
    jpudev_set_scale(0); /* the next holder begins with whole pictures */
}

/* A JPEG, whole: copied from the program straight into the unit's stream memory, and decoded. */
static int32_t node_write(struct file *f, const void *buf, uint32_t n) {
    uint8_t *at = NULL;
    int rc = jpudev_stage(n, &at);
    (void)f;
    waiting = false;
    jpudev_wait_sleeping(true);
    if (rc == KERR_OK && uspace_copy_in(at, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        rc = KERR_FAULT;
    }
    rc = rc != KERR_OK ? rc : jpudev_decode_staged(n, &picture);
    waiting = rc == KERR_OK, taken = 0;
    return rc == KERR_OK ? (int32_t)n : rc;
}

/* The picture of the last write, once: its luma, then its chroma, in as
 * many reads as the program makes of it (a read is given at most what the
 * system hands over at a time, which is less than a large picture). */
static int32_t node_read(struct file *f, void *buf, uint32_t n) {
    uint32_t all = picture.luma_bytes + picture.chroma_bytes, left = all - taken;
    (void)f;
    if (!waiting || left == 0) {
        return 0; /* nothing decoded, or all of it taken */
    }
    n = n < left ? n : left;
    if (uspace_copy_out((virt_t)(uintptr_t)buf, picture.luma + taken, n) != KERR_OK) { /* the two planes lie one after the other */
        return KERR_FAULT;
    }
    taken += n;
    return (int32_t)n;
}

static int32_t node_ioctl(struct file *f, uint32_t request, virt_t arg) {
    const struct jpeg_decoder_info info = {.width = picture.width, .height = picture.height, .rows = picture.rows,
                                           .luma_stride = picture.luma_stride, .chroma_stride = picture.chroma_stride,
                                           .luma_bytes = picture.luma_bytes, .chroma_bytes = picture.chroma_bytes,
                                           .sampling = (uint32_t)picture.sampling};
    (void)f;
    if (request == JPEG_DECODER_SCALE) {
        uint32_t by = 0;
        if (uspace_copy_in(&by, arg, sizeof by) != KERR_OK || by > 3u) {
            return KERR_INVAL;
        }
        jpudev_set_scale(by);
        return KERR_OK;
    }
    if (request != JPEG_DECODER_INFO) {
        return KERR_NOTTY;
    }
    return waiting ? uspace_copy_out(arg, &info, sizeof info) : KERR_AGAIN;
}

static const struct file_ops node_ops = {
    .open = node_open,
    .release = node_release,
    .read = node_read,
    .write = node_write,
    .ioctl = node_ioctl,
};

int jpudev_node_install(const struct device_owner *owner) {
    const struct chardev node = {.path = "/dev/jpeg-decoder", .ops = &node_ops, .owner = *owner, .major = 240u, .minor = 40u};
    return chardev_register(&node);
}
