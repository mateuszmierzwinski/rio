#include "kernel/vpu_pictures.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/vpubuf.h"
#include "kernel/dmamem.h"
#include "kernel/sched.h"
#include "kernel/vpu_cmd.h"
#include "kernel/vpu_session.h"
#include "lib/kfmt.h"

#define FRAMES_MAX 8u /* one "set frames" command's worth: more needs a second */
#define FRAMES_HELD 2u /* shown frames the screen may still be scanning */
#define PICTURE_LIMIT_NS 3000000000ull
#define BYTES_AS_THEY_ARE 0xfu

/* Arguments and answers of "set frames", "picture" and their queries. */
enum {
    A_OPTION = 0x0104,
    A_FRAME_INFO = 0x0118,
    A_PICTURE_SIZE = 0x011c,
    A_FRAME_NUMBERS = 0x0120,
    A_LUMA0 = 0x0134,   /* + 16 a frame */
    A_CHROMA0 = 0x0138,
    A_THIRD0 = 0x013c,  /* a shown frame's Cr; a kept frame's luma table */
    A_FOURTH0 = 0x0140, /* a kept frame's chroma table */
    A_MOTION0 = 0x01b4, /* + 4 a frame */
    A_TASK_BASE = 0x01d4,
    A_TASK_SIZE = 0x01d8,
    /* picture */
    A_READ_POINTER = 0x0118,
    A_WRITE_POINTER = 0x011c,
    A_STREAM_OPTION = 0x0120,
    A_CHANGE_MASK = 0x0128,
    A_USER_MASK = 0x012c,
    A_TEMPORAL = 0x0130,
    A_FORCE_LATENCY = 0x0134,
    A_SIDE_MEMORY_USE = 0x0150,
    /* the result query */
    A_REPORT_BASE = 0x0114,
    A_REPORT_SIZE = 0x0118,
    A_REPORT_PARAM = 0x011c,
    R_DECODED_INDEX = 0x0170,
    R_DISPLAY_INDEX = 0x0174,
    R_DECODED_OK = 0x01dc,
    /* frames given back */
    A_KEEP_SHOWN = 0x0118,
    A_GIVE_BACK = 0x011c,
    /* the read pointer query */
    R_READ_POINTER = 0x011c,
};

#define FRAMES_FIRST_AND_LAST ((1u << 4) | (1u << 3))
#define FRAME_FOR_SHOWING (1u << 28)  /* the unit writes it as it is shown, unpacked */
#define FRAME_PIXEL_ORDER (1u << 23)
#define FRAME_CHROMA_TOGETHER (1u << 16) /* NV12: Cb and Cr interleaved */
#define SIDE_MEMORY_FOR_ALL ((1u << 0) | (1u << 9) | (1u << 15))
#define CHANGES_WATCHED ((1u << 16) | (1u << 18) | (1u << 19) | (1u << 21) | (1u << 23) | (1u << 29))
#define INDEX_END 0xffffffffu      /* display: the stream is over */
#define INDEX_NO_FRAME 0xffffffffu /* decoded: no free frame to decode into */

static struct {
    struct vpubuf_sizes size;
    uint32_t count;       /* frames the decoder keeps for itself: what the stream needs */
    uint32_t shown_count; /* frames for showing: two more, held while the screen scans them */
    struct dma_mem kept, shown, motion, tables, task;
} frames;
static struct vpu_run run = {.rc = KERR_NODEV};
static const struct vpu_screen *screen;
static struct {
    bool on;
    uint64_t from, interval_ns;
    uint32_t held[FRAMES_HELD]; /* the frames last put up: the controller may still scan them */
} playing;

void vpu_pictures_set_screen(const struct vpu_screen *to) {
    screen = to;
}
static const uint32_t sum_at[VPU_SUMS] = {0u, 30u, 100u, 1000u};

static int unit_memory(const char *name, uint32_t bytes, struct dma_mem *m) {
    const struct dma_request want = {.name = name, .bytes = bytes, .one_run = true};
    int rc;
    dma_free(m);
    rc = dma_alloc(&want, m);
    if (rc == KERR_OK && dma_address(m, m->bytes - 1u) > UINT32_MAX) {
        dma_free(m);
        rc = KERR_NOMEM;
    }
    if (rc != KERR_OK) {
        kprintf("vpu: no %u KiB in one run below 4 GiB for %s (minikern.contig=)\n", bytes / 1024u, name);
    }
    return rc;
}

static uint32_t at(const struct dma_mem *m, uint32_t offset) {
    return (uint32_t)dma_address(m, offset);
}

static int make_the_frames(const struct vpu_stream *s) {
    const struct vpubuf_sizes *z = &frames.size;
    int rc;
    vpubuf_sizes_h264(s->width, s->height, &frames.size);
    frames.count = s->frames_needed;
    frames.shown_count = frames.count + FRAMES_HELD;
    if (frames.count == 0 || frames.shown_count > FRAMES_MAX) {
        return KERR_NOTSUP;
    }
    rc = unit_memory("vpu-kept", frames.count * (z->packed_luma + z->packed_chroma), &frames.kept);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-shown", frames.shown_count * z->shown, &frames.shown);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-motion", frames.count * z->motion, &frames.motion);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-tables", frames.count * (z->luma_table + z->chroma_table), &frames.tables);
    return rc != KERR_OK ? rc : unit_memory("vpu-task", vpubuf_task_bytes(s->vlc_bytes, s->param_bytes), &frames.task);
}

/* What both kinds of frame are told the same way. */
static void describe_frames(const struct vpu_stream *s, uint32_t info, uint32_t count) {
    vpu_wr(A_PICTURE_SIZE, (s->width << 16) | s->height);
    vpu_wr(A_FRAME_INFO, info | FRAME_PIXEL_ORDER | frames.size.stride);
    vpu_wr(A_OPTION, FRAMES_FIRST_AND_LAST);
    vpu_wr(A_FRAME_NUMBERS, (0u << 8) | (count - 1u));
}

/* The frames the unit writes pictures into as they are shown: NV12. */
static int register_shown_frames(const struct vpu_stream *s) {
    const struct vpubuf_sizes *z = &frames.size;
    describe_frames(s, FRAME_FOR_SHOWING | FRAME_CHROMA_TOGETHER, frames.shown_count);
    for (uint32_t i = 0; i < frames.shown_count; i++) {
        uint32_t luma = at(&frames.shown, i * z->shown);
        vpu_wr(A_LUMA0 + 16u * i, luma);
        vpu_wr(A_CHROMA0 + 16u * i, luma + z->shown_luma);
        vpu_wr(A_THIRD0 + 16u * i, luma + z->shown_luma + z->shown_luma / 4u);
        vpu_wr(A_FOURTH0 + 16u * i, 0);
        vpu_wr(A_MOTION0 + 4u * i, 0);
    }
    return vpu_command(vpu_session_instance(), COMMAND_SET_FRAMES);
}

/* The frames the decoder keeps for itself, packed, each with its tables and
 * motion vectors; and the task memory. */
static int register_kept_frames(const struct vpu_stream *s) {
    const struct vpubuf_sizes *z = &frames.size;
    vpu_wr(A_TASK_BASE, at(&frames.task, 0));
    vpu_wr(A_TASK_SIZE, vpubuf_task_bytes(s->vlc_bytes, s->param_bytes));
    describe_frames(s, 0, frames.count);
    for (uint32_t i = 0; i < frames.count; i++) {
        uint32_t luma = at(&frames.kept, i * (z->packed_luma + z->packed_chroma));
        uint32_t tables = at(&frames.tables, i * (z->luma_table + z->chroma_table));
        vpu_wr(A_LUMA0 + 16u * i, luma);
        vpu_wr(A_CHROMA0 + 16u * i, luma + z->packed_luma);
        vpu_wr(A_THIRD0 + 16u * i, tables);
        vpu_wr(A_FOURTH0 + 16u * i, tables + z->luma_table);
        vpu_wr(A_MOTION0 + 4u * i, at(&frames.motion, i * z->motion));
    }
    return vpu_command(vpu_session_instance(), COMMAND_SET_FRAMES);
}

static int register_the_frames(const struct vpu_stream *s) {
    int rc = register_shown_frames(s);
    rc = rc != KERR_OK ? rc : register_kept_frames(s);
    return rc != KERR_OK ? rc : vpu_cmd_taken(&run.fail);
}

/* One picture asked of the unit; how long until it said done, or
 * KERR_AGAIN when it wants more of the stream first. */
static int decode_one(void) {
    uint32_t read, write, option, raised = 0;
    uint64_t from = timer_ns(), took;
    int rc;
    vpu_session_stream_args(&read, &write, &option);
    vpu_wr(A_READ_POINTER, read);
    vpu_wr(A_WRITE_POINTER, write);
    vpu_wr(A_STREAM_OPTION, option);
    vpu_wr(A_SIDE_MEMORY_USE, SIDE_MEMORY_FOR_ALL);
    vpu_wr(A_USER_MASK, 0);
    vpu_wr(A_OPTION, 0);
    vpu_wr(A_TEMPORAL, 0);
    vpu_wr(A_CHANGE_MASK, CHANGES_WATCHED);
    vpu_wr(A_FORCE_LATENCY, 0);
    rc = vpu_command(vpu_session_instance(), COMMAND_PICTURE);
    rc = rc != KERR_OK ? rc : vpu_cmd_taken(&run.fail);
    rc = rc != KERR_OK ? rc : vpu_wait_reason(VPU_INT_PICTURE | VPU_INT_STREAM_EMPTY, PICTURE_LIMIT_NS, &raised);
    took = (timer_ns() - from) / 1000ull;
    run.unit_ms += (uint32_t)(took / 1000ull);
    run.worst_us = took > run.worst_us ? (uint32_t)took : run.worst_us;
    vpu_wr(R_RET_PICTURES_DONE, vpu_rd(R_RET_PICTURES_DONE) & ~1u);
    return rc == KERR_OK && (raised & VPU_INT_PICTURE) == 0 ? KERR_AGAIN : rc;
}

/* A sample of a shown frame: every sixteenth byte of its luma and chroma,
 * FNV-1a. The same walk on a software decoder's frame gives the same word. */
static uint32_t sum_of_frame(uint32_t index, uint32_t rows) {
    const uint8_t *p = (const uint8_t *)frames.shown.cpu + (uint64_t)index * frames.size.shown;
    uint32_t h = 2166136261u;
    for (uint32_t y = 0; y < rows + rows / 2u; y++) {
        const uint8_t *row = y < rows ? p + (uint64_t)y * frames.size.stride
                                      : p + frames.size.shown_luma + (uint64_t)(y - rows) * frames.size.stride;
        for (uint32_t x = 0; x < frames.size.stride; x += 16u) {
            h = (h ^ row[x]) * 16777619u;
        }
    }
    return h;
}

static void give_back(uint32_t index) {
    vpu_wr(A_GIVE_BACK, 1u << index);
    vpu_wr(A_KEEP_SHOWN, 0);
    (void)vpu_query(vpu_session_instance(), QUERY_SHOWN);
}

/* The frame on the screen at its time: the wait for it, then the plane
 * told where the picture is. How late it was is counted. */
static void put_up(uint32_t index, uint32_t rows) {
    uint64_t luma = dma_address(&frames.shown, (uint64_t)index * frames.size.shown);
    uint64_t due, now;
    if (run.shown == 0) {
        playing.from = timer_ns(); /* the film's clock starts with its first frame */
    }
    due = playing.from + (uint64_t)run.shown * playing.interval_ns;
    (void)sched_sleep_until(due);
    now = timer_ns();
    if (run.shown == 0) {
        (void)screen->show(luma, luma + frames.size.shown_luma, frames.size.stride, frames.size.stride, rows);
    } else {
        screen->next(luma, luma + frames.size.shown_luma);
    }
    if (now > due + playing.interval_ns) {
        uint32_t ms = (uint32_t)((now - due) / 1000000ull);
        run.late++, run.late_worst_ms = ms > run.late_worst_ms ? ms : run.late_worst_ms;
    }
}

/* A frame came out for showing: summed when it is one of the chosen; played,
 * it goes up and the one put up two before it is given back to the decoder
 * (the controller may scan the last for a frame more); not played, it is
 * given back at once. */
static void take_a_shown_frame(uint32_t index, uint32_t rows) {
    uint32_t back = index;
    for (uint32_t i = 0; i < VPU_SUMS && !playing.on; i++) {
        if (run.shown == sum_at[i]) {
            run.sum_at[i] = run.shown, run.sum[i] = sum_of_frame(index, rows);
        }
    }
    if (playing.on) {
        put_up(index, rows);
        back = playing.held[run.shown % FRAMES_HELD];
        playing.held[run.shown % FRAMES_HELD] = index;
    }
    run.shown++;
    if (!playing.on || run.shown > FRAMES_HELD) {
        give_back(back);
    }
}

/* The result of the picture command that just ended. False at the stream's end. */
static bool take_the_result(uint32_t rows) {
    uint32_t decoded, display;
    vpu_wr(A_REPORT_BASE, 0);
    vpu_wr(A_REPORT_SIZE, 0);
    vpu_wr(A_REPORT_PARAM, BYTES_AS_THEY_ARE);
    if (vpu_query(vpu_session_instance(), QUERY_RESULT) != KERR_OK || vpu_cmd_taken(&run.fail) != KERR_OK) {
        return false;
    }
    decoded = vpu_rd(R_DECODED_INDEX), display = vpu_rd(R_DISPLAY_INDEX);
    run.errors += vpu_rd(R_DECODED_OK) != 1u ? 1u : 0u;
    run.decoded += decoded < FRAMES_MAX ? 1u : 0u;
    run.no_frame += decoded == INDEX_NO_FRAME ? 1u : 0u;
    if (display < FRAMES_MAX) {
        take_a_shown_frame(display, rows);
    }
    if (vpu_query(vpu_session_instance(), QUERY_READ_POINTER) == KERR_OK) {
        vpu_session_read_at(vpu_rd(R_READ_POINTER));
    }
    return display != INDEX_END;
}

/* Pictures until the stream ends, the limit is reached or a command fails. */
static int decode_them_all(const struct vpu_stream *s, uint32_t limit) {
    uint32_t rows = s->height - s->crop_bottom - s->crop_top;
    bool more = true;
    int rc = KERR_OK;
    while (more && rc == KERR_OK && (limit == 0 || run.shown < limit)) {
        rc = vpu_session_feed();
        rc = rc != KERR_OK ? rc : decode_one();
        if (rc == KERR_AGAIN) {
            rc = KERR_OK; /* it asked for more of the stream: the next turn feeds it */
        } else if (rc == KERR_OK) {
            more = take_the_result(rows);
        }
    }
    return rc;
}

/* A played run's clock: H.264 gives its rate in fields, two a frame. */
static void start_playing(const struct vpu_stream *s, bool play) {
    playing.on = play && screen != NULL;
    playing.interval_ns = s->rate_num != 0 && s->rate_den != 0 ? 2000000000ull * s->rate_den / s->rate_num : 33333333ull;
}

int vpu_pictures_run(const char *path, uint32_t limit, bool play) {
    struct vpu_stream s;
    uint64_t from;
    run = (struct vpu_run){0};
    run.rc = vpu_session_open(path);
    vpu_session_stream(&s);
    start_playing(&s, play);
    run.rc = run.rc != KERR_OK ? run.rc : make_the_frames(&s);
    run.rc = run.rc != KERR_OK ? run.rc : register_the_frames(&s);
    from = timer_ns();
    run.rc = run.rc != KERR_OK ? run.rc : decode_them_all(&s, limit);
    run.wall_ms = (uint32_t)((timer_ns() - from) / 1000000ull);
    if (playing.on) {
        screen->hide();
    }
    vpu_session_close();
    kprintf("vpu: %s: rc %d, %u pictures decoded, %u shown in %u ms\n", path, run.rc, run.decoded, run.shown, run.wall_ms);
    return run.rc;
}

uint32_t vpu_pictures_status(char *out, uint32_t room) {
    size_t n;
    if (run.rc == KERR_NODEV) {
        return 0;
    }
    n = kfmt_snprintf(out, room,
                      "run: rc %d (fail 0x%x)\nrun_decoded: %u\nrun_shown: %u\nrun_errors: %u\nrun_no_frame: %u\n"
                      "run_wall_ms: %u\nrun_unit_ms: %u\nrun_worst_us: %u\nrun_shown_per_second: %u\n"
                      "run_played: %s\nrun_late: %u (worst %u ms)\n",
                      run.rc, run.fail, run.decoded, run.shown, run.errors, run.no_frame, run.wall_ms, run.unit_ms,
                      run.worst_us, run.wall_ms != 0 ? (uint32_t)((uint64_t)run.shown * 1000u / run.wall_ms) : 0u,
                      playing.on ? "yes" : "no", run.late, run.late_worst_ms);
    for (uint32_t i = 0; i < VPU_SUMS && n < room; i++) {
        n += kfmt_snprintf(out + n, room - n, "run_sum_%u: 0x%x\n", sum_at[i], run.sum[i]);
    }
    return n < room ? (uint32_t)n : room;
}
