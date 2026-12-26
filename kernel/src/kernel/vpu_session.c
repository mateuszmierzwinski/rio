#include "kernel/vpu_session.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/bytes.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/vpubuf.h"
#include "kernel/sched.h"
#include "kernel/dmamem.h"
#include "kernel/mem.h"
#include "kernel/vpu_cmd.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"

#define WORK_BYTES (1784u * 1024u)        /* an instance's working memory, the firmware's figure */
#define STREAM_BYTES (4u * 1024u * 1024u) /* the stream's buffer */
#define SIDE_MEMORY_BASE 0u               /* the unit's own static memory, as the unit addresses it */
#define SIDE_MEMORY_BYTES 0x2d000u
#define COMMANDS_QUEUED 2u
#define BYTES_AS_THEY_ARE 0xfu /* the stream, and reports, a byte at a time: nothing swapped */
#define HEADER_LIMIT_NS 2000000000ull

/* A session's command arguments and answers (byte offsets, see vpu_cmd.h). */
enum {
    /* create */
    A_WORK_BASE = 0x0114,
    A_WORK_SIZE = 0x0118,
    A_STREAM_BASE = 0x011c,
    A_STREAM_SIZE = 0x0120,
    A_STREAM_PARAM = 0x0124,
    A_SIDE_BASE = 0x0130,
    A_SIDE_SIZE = 0x0134,
    A_EXT_ADDR = 0x0138,
    A_QUEUE_DEPTH_LESS_ONE = 0x013c,
    A_CORE_INFO = 0x0194,
    /* read the header, decode a picture */
    A_OPTION = 0x0104,
    A_READ_POINTER = 0x0118,
    A_WRITE_POINTER = 0x011c,
    A_STREAM_OPTION = 0x0120,
    A_USER_MASK = 0x012c,
    /* the result query */
    A_REPORT_BASE = 0x0114,
    A_REPORT_SIZE = 0x0118,
    A_REPORT_PARAM = 0x011c,
    R_SEQ_PARAM = 0x0120,
    R_COLOR = 0x0124,
    R_RATE_NUM = 0x0130,
    R_RATE_DEN = 0x0134,
    R_FRAMES_NEEDED = 0x0138,
    R_REORDER_DELAY = 0x013c,
    R_PICTURE_SIZE = 0x014c,
    R_CROP_TOP_BOTTOM = 0x0150,
    R_CROP_LEFT_RIGHT = 0x0154,
    R_VLC_BYTES = 0x01b0,
    R_PARAM_BYTES = 0x01b4,
    R_ERROR = 0x01d8,
    R_DECODED = 0x01dc,
};

#define STREAM_ENDS_WHERE_WRITTEN (1u << 0) /* the write pointer is the end of what there is */
#define STREAM_HAS_ENDED (1u << 1)          /* and nothing more will come */
#define HEADER_NORMAL 1u

static const uint32_t instance = (VPU_CODEC_AVC << 16) | 0u; /* one session, number 0, H.264 */
static struct dma_mem work, stream_mem;
static bool created;
static uint8_t *file;                 /* the whole stream, read once */
static uint32_t file_bytes, fed;      /* its size; how much of it is in the buffer so far */
static uint32_t read_at, write_at;    /* offsets into the stream's buffer */
static struct vpu_stream stream = {.rc = KERR_NODEV};

/* One run below 4 GiB past the caches, or nothing. */
static int unit_memory(const char *name, uint32_t bytes, struct dma_mem *m) {
    const struct dma_request want = {.name = name, .bytes = bytes, .one_run = true};
    int rc = m->area != NULL ? KERR_OK : dma_alloc(&want, m);
    if (rc == KERR_OK && dma_address(m, m->bytes - 1u) > UINT32_MAX) {
        dma_free(m);
        rc = KERR_NOMEM;
    }
    return rc;
}

static int create_the_instance(void) {
    int rc = unit_memory("vpu-work", WORK_BYTES, &work);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-stream", STREAM_BYTES, &stream_mem);
    if (rc != KERR_OK || created) {
        return rc;
    }
    vpu_wr(A_CORE_INFO, 1);
    vpu_wr(A_WORK_BASE, (uint32_t)dma_address(&work, 0));
    vpu_wr(A_WORK_SIZE, WORK_BYTES);
    vpu_wr(A_SIDE_BASE, SIDE_MEMORY_BASE);
    vpu_wr(A_SIDE_SIZE, SIDE_MEMORY_BYTES);
    vpu_wr(A_STREAM_BASE, (uint32_t)dma_address(&stream_mem, 0));
    vpu_wr(A_STREAM_SIZE, STREAM_BYTES);
    vpu_wr(A_STREAM_PARAM, BYTES_AS_THEY_ARE);
    vpu_wr(A_EXT_ADDR, 0);
    vpu_wr(A_QUEUE_DEPTH_LESS_ONE, COMMANDS_QUEUED - 1u);
    rc = vpu_command(instance, COMMAND_CREATE);
    rc = rc != KERR_OK ? rc : vpu_cmd_taken(&stream.fail);
    created = rc == KERR_OK;
    return rc;
}

static uint32_t stream_base(void) {
    return (uint32_t)dma_address(&stream_mem, 0);
}

static uint32_t stream_option(void) {
    return STREAM_ENDS_WHERE_WRITTEN | (fed == file_bytes ? STREAM_HAS_ENDED : 0u);
}

/* As much more of the file as the buffer has room for, round its end. */
static void fill_the_stream(void) {
    uint32_t room = vpubuf_ring_room(STREAM_BYTES, read_at, write_at);
    uint32_t n = file_bytes - fed < room ? file_bytes - fed : room;
    uint32_t first = n < STREAM_BYTES - write_at ? n : STREAM_BYTES - write_at;
    memcpy((uint8_t *)stream_mem.cpu + write_at, file + fed, first);
    memcpy(stream_mem.cpu, file + fed + first, n - first);
    dma_publish();
    write_at = vpubuf_ring_advance(STREAM_BYTES, write_at, n);
    fed += n;
}

static int read_the_file(const char *path) {
    int rc = xfsmount_read_file(path, 64u * 1024u * 1024u, &file, &file_bytes);
    if (rc != KERR_OK) {
        kprintf("vpu: %s could not be read (rc %d)\n", path, rc);
    }
    fed = read_at = write_at = 0;
    return rc;
}

int vpu_session_feed(void) {
    uint32_t before = fed;
    int rc;
    fill_the_stream();
    if (fed == before && fed != file_bytes) {
        return KERR_OK; /* no room: nothing new to tell */
    }
    vpu_wr(A_STREAM_OPTION, stream_option());
    vpu_wr(A_WRITE_POINTER, stream_base() + write_at);
    rc = vpu_command(instance, COMMAND_MORE_STREAM);
    return rc != KERR_OK ? rc : vpu_cmd_taken(&stream.fail);
}

void vpu_session_read_at(uint32_t address) {
    uint32_t offset = address - stream_base();
    read_at = offset < STREAM_BYTES ? offset : 0u;
}

void vpu_session_stream_args(uint32_t *read, uint32_t *write, uint32_t *option) {
    *read = stream_base() + read_at;
    *write = stream_base() + write_at;
    *option = stream_option();
}

uint32_t vpu_session_instance(void) {
    return instance;
}

/* The header command, and the wait for the unit to say it has read it. */
static int read_the_header(void) {
    uint32_t raised = 0;
    uint64_t from = timer_ns();
    int rc;
    vpu_wr(A_READ_POINTER, stream_base() + read_at);
    vpu_wr(A_WRITE_POINTER, stream_base() + write_at);
    vpu_wr(A_STREAM_OPTION, stream_option());
    vpu_wr(A_OPTION, HEADER_NORMAL);
    vpu_wr(A_USER_MASK, 0);
    rc = vpu_command(instance, COMMAND_READ_HEADER);
    rc = rc != KERR_OK ? rc : vpu_cmd_taken(&stream.fail);
    rc = rc != KERR_OK ? rc : vpu_wait_reason(VPU_INT_SEQ, HEADER_LIMIT_NS, &raised);
    stream.took_ms = (uint32_t)((timer_ns() - from) / 1000000ull);
    vpu_wr(R_RET_SEQ_DONE, vpu_rd(R_RET_SEQ_DONE) & ~1u);
    return rc;
}

static void take_the_answers(void) {
    uint32_t size = vpu_rd(R_PICTURE_SIZE), lr = vpu_rd(R_CROP_LEFT_RIGHT), tb = vpu_rd(R_CROP_TOP_BOTTOM);
    uint32_t color = vpu_rd(R_COLOR);
    stream.width = size >> 16, stream.height = size & 0xffffu;
    stream.crop_left = lr >> 16, stream.crop_right = lr & 0xffffu;
    stream.crop_top = tb >> 16, stream.crop_bottom = tb & 0xffffu;
    stream.frames_needed = vpu_rd(R_FRAMES_NEEDED);
    stream.reorder_delay = vpu_rd(R_REORDER_DELAY);
    stream.rate_num = vpu_rd(R_RATE_NUM), stream.rate_den = vpu_rd(R_RATE_DEN);
    stream.luma_bits = color & 0xfu, stream.chroma_bits = (color >> 4) & 0xfu;
    stream.profile = (vpu_rd(R_SEQ_PARAM) >> 24) & 0x7fu;
    stream.vlc_bytes = vpu_rd(R_VLC_BYTES), stream.param_bytes = vpu_rd(R_PARAM_BYTES);
}

/* What the header command found: asked for, then read from the answers. */
static int ask_what_it_found(void) {
    int rc;
    vpu_wr(A_REPORT_BASE, 0);
    vpu_wr(A_REPORT_SIZE, 0);
    vpu_wr(A_REPORT_PARAM, BYTES_AS_THEY_ARE);
    rc = vpu_query(instance, QUERY_RESULT);
    rc = rc != KERR_OK ? rc : vpu_cmd_taken(&stream.fail);
    if (rc != KERR_OK) {
        return rc;
    }
    if (vpu_rd(R_DECODED) != 1u) {
        stream.error = vpu_rd(R_ERROR);
        rc = KERR_IO;
    }
    take_the_answers();
    return rc;
}

int vpu_session_open(const char *path) {
    stream = (struct vpu_stream){0};
    stream.rc = created ? KERR_BUSY : create_the_instance();
    stream.rc = stream.rc != KERR_OK ? stream.rc : read_the_file(path);
    if (stream.rc == KERR_OK) {
        fill_the_stream();
        stream.rc = read_the_header();
    }
    stream.rc = stream.rc != KERR_OK ? stream.rc : ask_what_it_found();
    kprintf("vpu: header of %s: rc %d, %ux%u, %u frames needed, %u ms\n", path, stream.rc, stream.width, stream.height,
            stream.frames_needed, stream.took_ms);
    return stream.rc;
}

/* The unit may still be at a picture: asked again a few times. */
static void destroy_the_instance(void) {
    uint32_t why = 0;
    for (uint32_t tries = 0; created && tries < 50u; tries++) {
        if (vpu_command(instance, COMMAND_DESTROY) == KERR_OK && vpu_rd(R_RET_SUCCESS) != 0) {
            created = false;
        } else {
            why = vpu_rd(R_RET_FAIL_REASON);
            (void)sched_sleep_until(timer_ns() + 5000000ull);
        }
    }
    if (created) {
        kprintf("vpu: the session would not end (reason 0x%x)\n", why);
    }
}

void vpu_session_close(void) {
    destroy_the_instance();
    kfree(file);
    file = NULL, file_bytes = fed = 0;
}

int vpu_session_probe(const char *path) {
    int rc = vpu_session_open(path);
    vpu_session_close();
    return rc;
}

void vpu_session_stream(struct vpu_stream *out) {
    *out = stream;
}

uint32_t vpu_session_status(char *out, uint32_t room) {
    size_t at;
    if (stream.rc == KERR_NODEV) {
        return 0;
    }
    at = kfmt_snprintf(out, room,
                       "stream: rc %d (fail 0x%x, error 0x%x)\nstream_size: %ux%u\nstream_crop: left %u right %u top %u "
                       "bottom %u\nstream_frames_needed: %u\nstream_reorder_delay: %u\nstream_rate: %u/%u\nstream_bits: %u/%u\n"
                       "stream_profile: %u\nstream_task_bytes: vlc %u param %u\nstream_header_ms: %u\n",
                       stream.rc, stream.fail, stream.error, stream.width, stream.height, stream.crop_left,
                       stream.crop_right, stream.crop_top, stream.crop_bottom, stream.frames_needed, stream.reorder_delay,
                       stream.rate_num, stream.rate_den, stream.luma_bits, stream.chroma_bits, stream.profile,
                       stream.vlc_bytes, stream.param_bytes, stream.took_ms);
    return at < room ? (uint32_t)at : room;
}
