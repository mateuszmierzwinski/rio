#include "kernel/vpu_node.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/area.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/vpu_pictures.h"
#include "kernel/vpu_session.h"
#include "kernel/vpudev.h"
#include "lib/kfmt.h"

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

/* **A write is taken whole or not at all.** The unit is told the stream ends
 * where it was written to, and decodes what it has as whole pictures: a
 * picture that reached it in two parts, with the unit running dry between
 * them, came out broken, and every picture built on it after (found
 * 2026-12-27 with a test that wrote 64 KiB at a time: frame 250 of a film
 * was 23 levels a channel from a software decoder's, and 2 when the unit
 * was never let run dry). So a program writes whole pictures (access
 * units) in one call each, and a call with no room for all of it takes
 * none ("again"); one larger than the buffer can never be taken (EFBIG). */
static int32_t node_write(struct file *f, const void *buf, uint32_t n) {
    uint32_t took = 0;
    (void)f;
    if (n > vpu_session_most()) {
        return KERR_FBIG;
    }
    enter();
    if (n <= vpu_session_room()) {
        took = vpu_session_push(buf, n);
    }
    if (took != 0 && node.header_read && vpu_pictures_waiting()) {
        (void)vpu_session_tell(); /* a command that waits for the stream goes on; the next command is told where the stream ends anyway */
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

/* Frames handed to programs since the boot: read once a second it is a film's rate that asks nothing
 * of the player (a player's own log is a write to a file, and can be what stalls it). */
static uint32_t frames_given;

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
        frames_given += step.frame ? 1u : 0u;
    }
    return rc;
}

uint32_t vpu_node_status(char *out, uint32_t room) {
    size_t n = kfmt_snprintf(out, room, "node_frames_given: %u\n", frames_given);
    return n < room ? (uint32_t)n : room;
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

static int32_t (*gpu_export)(struct area *part);

void vpu_node_set_gpu_export(int32_t (*export)(struct area *part)) {
    gpu_export = export;
}

/* A frame as a GPU buffer: the whole pages it lies in, as a part of the
 * frames' area (the part holds the area: the memory outlives the session
 * for as long as the program keeps the descriptor). The unit writes past
 * the caches, so there is nothing to write out first. */
static int32_t ioctl_frame_gpu(virt_t arg) {
    struct vpu_frame_gpu g;
    struct area *frames = NULL, *part = NULL;
    uint64_t offset = 0, from;
    uint32_t bytes = 0;
    int rc;
    if (gpu_export == NULL) {
        return KERR_NOTTY;
    }
    if (uspace_copy_in(&g, arg, sizeof g) != KERR_OK) {
        return KERR_FAULT;
    }
    if (!node.header_read || vpu_pictures_frame_memory(g.index, &frames, &offset, &bytes, &g.chroma_at) != KERR_OK) {
        return KERR_INVAL;
    }
    from = offset & ~(uint64_t)(PAGE_SIZE - 1u);
    g.inside = (uint32_t)(offset - from), g.reserved = 0;
    if (uspace_copy_out(arg, &g, sizeof g) != KERR_OK) {
        return KERR_FAULT;
    }
    rc = area_part(frames, from, (g.inside + (uint64_t)bytes + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u), "video_frame", 0,
                   &part);
    return rc != KERR_OK ? rc : gpu_export(part);
}

/* Where a frame lies in the device's mapping (vpu_node.h). */
static int32_t ioctl_frame_at(virt_t arg) {
    struct vpu_frame_at at;
    struct area *frames = NULL;
    if (uspace_copy_in(&at, arg, sizeof at) != KERR_OK) {
        return KERR_FAULT;
    }
    if (!node.header_read ||
        vpu_pictures_frame_memory(at.index, &frames, &at.offset, &at.bytes, &at.chroma_at) != KERR_OK) {
        return KERR_INVAL;
    }
    at.reserved = 0;
    vpu_pictures_frame_for_cpu(at.index); /* the caller reads it next */
    return uspace_copy_out(arg, &at, sizeof at) != KERR_OK ? KERR_FAULT : 0;
}

/* The frames' memory for a mapping of the device: one area, the mapping's
 * offset the place in it. None before the stream's header said how large
 * the frames are. The mapping holds the area, so it outlives the session. */
static struct area *node_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    struct area *frames = NULL;
    uint64_t first = 0;
    uint32_t bytes = 0, chroma_at = 0;
    (void)f;
    if (!node.header_read || vpu_pictures_frame_memory(0, &frames, &first, &bytes, &chroma_at) != KERR_OK) {
        return NULL;
    }
    *inside = offset;
    return frames;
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
    case VPU_IOC_FRAME_GPU:
        return ioctl_frame_gpu(arg);
    case VPU_IOC_FRAME_AT:
        return ioctl_frame_at(arg);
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
    .map_area = node_map_area,
};

int vpu_node_install(const struct device_owner *owner) {
    const struct chardev device = {.path = VPU_NODE_PATH, .ops = &node_ops, .owner = *owner, .major = 240, .minor = 0};
    int rc = chardev_register(&device);
    if (rc != KERR_OK) {
        kprintf("vpu: %s could not be registered (rc %d)\n", VPU_NODE_PATH, rc);
    }
    return rc;
}
