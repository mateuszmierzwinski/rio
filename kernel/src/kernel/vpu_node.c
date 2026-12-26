#include "kernel/vpu_node.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/vpu_pictures.h"
#include "kernel/vpu_session.h"
#include "kernel/vpudev.h"

#define HEADER_WANTS_BYTES (16u * 1024u) /* pushed before the header is tried, unless the stream ended: a film that
                                         * opens on black sends less than 256 KiB in its first two seconds */
#define STEP_PATIENCE_NS 40000000ull      /* a call gives the writer its turn after this long */
#define STEPS_A_CALL 8u                   /* pictures decoded for one NEXT before it says "again" */

static struct {
    bool held;        /* somebody has it open */
    bool header_read; /* the header is parsed and the frames are registered */
    bool busy;        /* a call is at the unit: its commands are not interleaved */
    struct file *file; /* the holder's: woken when the stream's buffer has room again */
} node;

/* One call at the unit at a time: a command is several register writes and
 * a wait that lets the kernel lock go. Whoever is in is not ended there. */
static void enter(void) {
    while (node.busy) {
        (void)sched_wait_on(&node.busy, timer_ns() + 1000000000ull);
    }
    node.busy = true;
    sched_hold(1);
}

static void leave(void) {
    node.busy = false;
    sched_hold(-1);
    (void)sched_wake_on(&node.busy, 1);
}

static int32_t node_open(struct file *f) {
    int rc;
    if (node.held) {
        return KERR_BUSY;
    }
    rc = vpudev_boot();
    rc = rc != KERR_OK ? rc : vpu_session_start();
    if (rc != KERR_OK) {
        return rc;
    }
    f->priv = &node;
    node.file = f;
    node.held = true, node.header_read = false;
    vpu_pictures_be_patient_for(STEP_PATIENCE_NS);
    return KERR_OK;
}

static int32_t node_write(struct file *f, const void *buf, uint32_t n) {
    uint32_t took;
    (void)f;
    enter();
    took = vpu_session_push(buf, n);
    if (took != 0 && node.header_read) {
        (void)vpu_session_tell();
    }
    leave();
    return took != 0 ? (int32_t)took : KERR_AGAIN;
}

/* The header, once enough of the stream is there, and the frames for it. */
static int read_the_header(void) {
    int rc;
    if (vpu_session_pushed() < HEADER_WANTS_BYTES && !vpu_session_ended()) {
        return KERR_AGAIN;
    }
    rc = vpu_session_header();
    rc = rc != KERR_OK ? rc : vpu_pictures_begin();
    node.header_read = rc == KERR_OK;
    return rc;
}

static void describe(const struct vpu_step *step, struct vpu_frame_info *info) {
    struct vpu_stream s;
    uint32_t count;
    vpu_session_stream(&s);
    *info = (struct vpu_frame_info){.index = step->index, .ended = step->ended ? 1u : 0u};
    vpu_pictures_geometry(&info->width, &info->height, &info->stride, &count);
    info->rate_num = s.rate_num, info->rate_den = s.rate_den;
}

/* Pictures until one comes out for showing or the stream ends. */
static int next_frame(struct vpu_frame_info *info) {
    struct vpu_step step = {0};
    int rc = node.header_read ? KERR_OK : read_the_header();
    for (uint32_t i = 0; rc == KERR_OK && i < STEPS_A_CALL && !step.frame && !step.ended; i++) {
        rc = vpu_pictures_step(&step);
    }
    if (rc == KERR_OK && !step.frame && !step.ended) {
        rc = KERR_AGAIN;
    }
    if (rc == KERR_OK) {
        describe(&step, info);
    }
    return rc;
}

/* **A writer that found the buffer full sleeps in `write` until it is told
 * there is room** (a blocking descriptor's "again" is a wait in the kernel):
 * each call here reads the unit's read pointer anew, so it tells. Without
 * this a player's reader slept on, its sound ran dry and the film stood. */
static int32_t ioctl_next(virt_t arg) {
    struct vpu_frame_info info;
    int rc;
    enter();
    rc = next_frame(&info);
    leave();
    chardev_wake(node.file);
    if (rc != KERR_OK) {
        return rc;
    }
    return uspace_copy_out(arg, &info, sizeof info) == KERR_OK ? 0 : KERR_FAULT;
}

/* SHOW and DROP: a frame's number from the program, checked by who takes it. */
static int32_t ioctl_frame(virt_t arg, bool show) {
    uint32_t index = 0, width, height, stride, count;
    int rc = KERR_OK;
    if (uspace_copy_in(&index, arg, sizeof index) != KERR_OK) {
        return KERR_FAULT;
    }
    vpu_pictures_geometry(&width, &height, &stride, &count);
    if (!node.header_read || index >= count) {
        return KERR_INVAL;
    }
    enter();
    if (show) {
        rc = vpu_pictures_put_up(index);
    } else {
        vpu_pictures_give_back(index);
    }
    leave();
    return rc;
}

static int32_t ioctl_end(void) {
    enter();
    vpu_session_end_of_stream();
    if (node.header_read) {
        (void)vpu_session_tell();
    }
    leave();
    return 0;
}

static int32_t node_ioctl(struct file *f, uint32_t request, virt_t arg) {
    (void)f;
    switch (request) {
    case VPU_IOC_NEXT:
        return ioctl_next(arg);
    case VPU_IOC_SHOW:
        return ioctl_frame(arg, true);
    case VPU_IOC_DROP:
        return ioctl_frame(arg, false);
    case VPU_IOC_END:
        return ioctl_end();
    default:
        return KERR_NOTTY;
    }
}

static void node_release(struct file *f) {
    (void)f;
    enter();
    vpu_pictures_end();
    vpu_session_close();
    node.held = false, node.header_read = false;
    node.file = NULL;
    leave();
}

static const struct file_ops node_ops = {
    .open = node_open,
    .write = node_write,
    .ioctl = node_ioctl,
    .release = node_release,
};

int vpu_node_install(const struct device_owner *owner) {
    const struct chardev device = {.path = VPU_NODE_PATH, .ops = &node_ops, .owner = *owner, .major = 240, .minor = 0};
    int rc = chardev_register(&device);
    if (rc != KERR_OK) {
        kprintf("vpu: %s could not be registered (rc %d)\n", VPU_NODE_PATH, rc);
    }
    return rc;
}
