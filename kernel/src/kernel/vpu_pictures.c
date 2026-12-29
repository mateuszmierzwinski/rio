#include "kernel/klock.h"
#include "kernel/vpu_pictures.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/area.h"
#include "core/bytes.h"
#include "core/errno.h"
#include "core/vpubuf.h"
#include "kernel/dmamem.h"
#include "kernel/mem.h"
#include "kernel/xfsmount.h"
#include "kernel/sched.h"
#include "kernel/vpu_cmd.h"
#include "kernel/vpu_session.h"
#include "lib/kfmt.h"

#define FRAMES_MAX 8u /* one "set frames" command's worth: more needs a second */
/* Shown frames beyond what the stream needs. A player that shows on the
 * plane holds two (FRAMES_HELD); a browser has several on their way to its
 * compositor at once and had the unit run dry with two. Told to the unit in
 * batches of FRAMES_MAX (2026-12-27). */
#define FRAMES_SPARE 12u
#define SHOWN_MAX 24u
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

#define FRAMES_LAST_BATCH (1u << 4)
#define FRAMES_FIRST_BATCH (1u << 3)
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
static struct {
    bool asked;           /* a picture command is with the unit, not yet answered */
    uint64_t patience_ns; /* how long one wait for it may be */
} picture = {.patience_ns = PICTURE_LIMIT_NS};
static const struct vpu_screen *screen;
static struct {
    uint32_t up;                /* frames put up so far */
    uint32_t held[FRAMES_HELD]; /* the last ones: the controller may still scan them */
    uint32_t rows;              /* a frame's rows that are picture */
} showing;

void vpu_pictures_set_screen(const struct vpu_screen *to) {
    screen = to;
}
static const uint32_t sum_at[VPU_SUMS] = {0u, 30u, 100u, 1000u};

static uint64_t whole_pages(uint32_t bytes) {
    return ((uint64_t)bytes + AREA_PAGE - 1u) & ~(uint64_t)(AREA_PAGE - 1u);
}

/* **Memory of the size wanted is used again.** A stream begun anew at the
 * size it had (a seek, a browser's skip to a key frame) asked for a second
 * set while frames of the first were still a program's GPU buffers, which
 * keep the area: two sets of 1080p do not fit the pool, and the stream was
 * refused (2026-12-27). What only the unit reads is zeroed as fresh memory
 * is; the shown frames are left as they are, since a program may still be
 * showing one, and the unit writes a frame whole before it gives it out. */
#define ZERO_STEP (64u << 10)

/* The unit's memory of the film before, zeroed for the next a piece at a
 * time with others let in between: it lies past the caches, where a store
 * is a trip to DRAM, and all of it at once was 14.9 ms in one hold of the
 * kernel lock each time a film was started (the longest hold left under a
 * browser's start; plan K4.2, 2026-12-29). The session is one holder's, and
 * its calls already sleep at every command of the unit. */
static void zero_letting_others_in(void *memory, uint64_t bytes) {
    for (uint64_t at = 0; at < bytes; at += ZERO_STEP) {
        memset((uint8_t *)memory + at, 0, bytes - at < ZERO_STEP ? bytes - at : ZERO_STEP);
        klock_let_others_in_when_long();
    }
}

static int unit_memory_of(const char *name, uint32_t bytes, struct dma_mem *m, bool cached) {
    const struct dma_request want = {.name = name, .bytes = bytes, .one_run = true, .snoops = cached};
    int rc;
    if (m->area != NULL && m->bytes == whole_pages(bytes)) {
        if (!cached) {
            zero_letting_others_in(m->cpu, m->bytes);
        }
        return KERR_OK;
    }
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

/* Memory only the unit and other devices touch: past the caches. */
static int unit_memory(const char *name, uint32_t bytes, struct dma_mem *m) {
    return unit_memory_of(name, bytes, m, false);
}

/* The shown frames: **ordinary, cached memory**, because a program may read
 * them with a processor (VPU_IOC_FRAME_AT), and reading memory past the
 * caches is a trip to DRAM for every load: 34 ms to copy one 1080p frame
 * out, more than the frame lasts (2026-12-27). The unit does not look in the
 * caches, so the two rules of such memory are kept here: what the processor
 * wrote (the zeroes it was given with) is written out before the unit
 * starts, and a frame's range is dropped from the caches before a processor
 * reads it (`vpu_pictures_frame_for_cpu`). No processor writes a frame. */
static int shown_memory(uint32_t bytes) {
    int rc = unit_memory_of("vpu-shown", bytes, &frames.shown, true);
    if (rc == KERR_OK) {
        area_sync_for_device(frames.shown.area, 0, frames.shown.bytes);
    }
    return rc;
}

static uint32_t at(const struct dma_mem *m, uint32_t offset) {
    return (uint32_t)dma_address(m, offset);
}

/* What the five areas of a stream take. */
struct frame_bytes {
    uint32_t kept, shown, motion, tables, task;
};

static void bytes_of_the_frames(const struct vpu_stream *s, struct frame_bytes *b) {
    const struct vpubuf_sizes *z = &frames.size;
    b->kept = frames.count * (z->packed_luma + z->packed_chroma);
    b->shown = frames.shown_count * z->shown;
    b->motion = frames.count * z->motion;
    b->tables = frames.count * (z->luma_table + z->chroma_table);
    b->task = vpubuf_task_bytes(s->vlc_bytes, s->param_bytes);
}

/* Areas of another size are all let go before any is made, and the makers
 * below ask for the largest first: each must be one run, and made one at a
 * time in place of its like, the shown frames of a larger stream found no
 * run between the smaller stream's other areas with 91 MiB free. */
static void let_go_the_misfits(const struct frame_bytes *b) {
    struct dma_mem *const areas[] = {&frames.kept, &frames.shown, &frames.motion, &frames.tables, &frames.task};
    const uint32_t wanted[] = {b->kept, b->shown, b->motion, b->tables, b->task};
    for (uint32_t i = 0; i < sizeof areas / sizeof areas[0]; i++) {
        if (areas[i]->bytes != whole_pages(wanted[i])) {
            dma_free(areas[i]);
        }
    }
}

static int make_the_frames(const struct vpu_stream *s) {
    struct frame_bytes b;
    int rc;
    vpubuf_sizes_h264(s->width, s->height, &frames.size);
    frames.count = s->frames_needed;
    frames.shown_count = frames.count + FRAMES_SPARE;
    if (frames.count == 0 || frames.count > FRAMES_MAX || frames.shown_count > SHOWN_MAX) {
        return KERR_NOTSUP;
    }
    bytes_of_the_frames(s, &b);
    let_go_the_misfits(&b);
    rc = shown_memory(b.shown);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-kept", b.kept, &frames.kept);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-task", b.task, &frames.task);
    rc = rc != KERR_OK ? rc : unit_memory("vpu-tables", b.tables, &frames.tables);
    return rc != KERR_OK ? rc : unit_memory("vpu-motion", b.motion, &frames.motion);
}

/* What both kinds of frame are told the same way. */
static void describe_batch(const struct vpu_stream *s, uint32_t info, uint32_t first, uint32_t last, uint32_t count) {
    vpu_wr(A_PICTURE_SIZE, (s->width << 16) | s->height);
    vpu_wr(A_FRAME_INFO, info | FRAME_PIXEL_ORDER | frames.size.stride);
    vpu_wr(A_OPTION, (last + 1u == count ? FRAMES_LAST_BATCH : 0u) | (first == 0 ? FRAMES_FIRST_BATCH : 0u));
    vpu_wr(A_FRAME_NUMBERS, (first << 8) | last);
}

static void describe_frames(const struct vpu_stream *s, uint32_t info, uint32_t count) {
    describe_batch(s, info, 0, count - 1u, count);
}

/* The frames the unit writes pictures into as they are shown: NV12. */
static int register_shown_batch(const struct vpu_stream *s, uint32_t first, uint32_t last) {
    const struct vpubuf_sizes *z = &frames.size;
    describe_batch(s, FRAME_FOR_SHOWING | FRAME_CHROMA_TOGETHER, first, last, frames.shown_count);
    for (uint32_t i = first; i <= last; i++) {
        uint32_t luma = at(&frames.shown, i * z->shown), slot = i - first;
        vpu_wr(A_LUMA0 + 16u * slot, luma);
        vpu_wr(A_CHROMA0 + 16u * slot, luma + z->shown_luma);
        vpu_wr(A_THIRD0 + 16u * slot, luma + z->shown_luma + z->shown_luma / 4u);
        vpu_wr(A_FOURTH0 + 16u * slot, 0);
        vpu_wr(A_MOTION0 + 4u * slot, 0);
    }
    return vpu_command(vpu_session_instance(), COMMAND_SET_FRAMES);
}

/* The shown frames, a command's worth at a time: each batch says the
 * frames' numbers it holds and whether it is the first and the last. */
static int register_shown_frames(const struct vpu_stream *s) {
    int rc = KERR_OK;
    for (uint32_t first = 0; rc == KERR_OK && first < frames.shown_count; first += FRAMES_MAX) {
        uint32_t last = first + FRAMES_MAX <= frames.shown_count ? first + FRAMES_MAX - 1u : frames.shown_count - 1u;
        rc = register_shown_batch(s, first, last);
        rc = rc == KERR_OK && last + 1u < frames.shown_count ? vpu_cmd_taken(&run.fail) : rc;
    }
    return rc;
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

/* A picture command's arguments, and the command. */
static int ask_for_a_picture(void) {
    uint32_t read, write, option;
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
    return rc != KERR_OK ? rc : vpu_cmd_taken(&run.fail);
}

/* One picture out of the unit: asked for unless one is asked for already,
 * then waited for. KERR_AGAIN when the unit wants more of the stream first,
 * or has not finished within `patience_ns`: **the command is still its to
 * finish, and is not asked again** (asked again, the queue of two fills and
 * results come out of step: a played film stalled for seconds).
 */
static int decode_one(void) {
    uint32_t raised = 0;
    uint64_t from = timer_ns(), took;
    int rc = picture.asked ? KERR_OK : ask_for_a_picture();
    if (rc != KERR_OK) {
        return rc;
    }
    picture.asked = true;
    rc = vpu_wait_reason(VPU_INT_PICTURE | VPU_INT_STREAM_EMPTY, picture.patience_ns, &raised);
    took = (timer_ns() - from) / 1000ull;
    run.unit_ms += (uint32_t)(took / 1000ull);
    run.worst_us = took > run.worst_us ? (uint32_t)took : run.worst_us;
    if ((raised & VPU_INT_PICTURE) == 0) {
        return rc == KERR_OK || picture.patience_ns < PICTURE_LIMIT_NS ? KERR_AGAIN : rc;
    }
    picture.asked = false;
    vpu_wr(R_RET_PICTURES_DONE, vpu_rd(R_RET_PICTURES_DONE) & ~1u);
    return KERR_OK;
}

/* A sample of a shown frame: every sixteenth byte of its luma and chroma,
 * FNV-1a. The same walk on a software decoder's frame gives the same word. */
static uint32_t sum_of_frame(uint32_t index, uint32_t rows) {
    const uint8_t *p = (const uint8_t *)frames.shown.cpu + (uint64_t)index * frames.size.shown;
    uint32_t h = 2166136261u;
    vpu_pictures_frame_for_cpu(index);
    for (uint32_t y = 0; y < rows + rows / 2u; y++) {
        const uint8_t *row = y < rows ? p + (uint64_t)y * frames.size.stride
                                      : p + frames.size.shown_luma + (uint64_t)(y - rows) * frames.size.stride;
        for (uint32_t x = 0; x < frames.size.stride; x += 16u) {
            h = (h ^ row[x]) * 16777619u;
        }
    }
    return h;
}

void vpu_pictures_give_back(uint32_t index) {
    vpu_wr(A_GIVE_BACK, 1u << index);
    vpu_wr(A_KEEP_SHOWN, 0);
    (void)vpu_query(vpu_session_instance(), QUERY_SHOWN);
}

int vpu_pictures_put_up(uint32_t index) {
    uint64_t luma = dma_address(&frames.shown, (uint64_t)index * frames.size.shown);
    uint32_t back = showing.held[showing.up % FRAMES_HELD];
    if (screen == NULL || index >= frames.shown_count) {
        return screen == NULL ? KERR_NODEV : KERR_INVAL;
    }
    if (showing.up == 0) {
        (void)screen->show(luma, luma + frames.size.shown_luma, frames.size.stride, frames.size.stride, showing.rows);
    } else {
        screen->next(luma, luma + frames.size.shown_luma);
    }
    showing.held[showing.up % FRAMES_HELD] = index;
    if (++showing.up > FRAMES_HELD) {
        vpu_pictures_give_back(back);
    }
    return KERR_OK;
}

int vpu_pictures_frame_memory(uint32_t index, struct area **area, uint64_t *offset, uint32_t *bytes, uint32_t *chroma_at) {
    if (frames.shown.area == NULL || index >= frames.shown_count) {
        return KERR_INVAL;
    }
    *area = frames.shown.area;
    *offset = (uint64_t)index * frames.size.shown;
    *bytes = frames.size.shown, *chroma_at = frames.size.shown_luma;
    return KERR_OK;
}

void vpu_pictures_frame_for_cpu(uint32_t index) {
    if (frames.shown.area != NULL && index < frames.shown_count) {
        area_sync_for_cpu(frames.shown.area, (uint64_t)index * frames.size.shown, frames.size.shown);
    }
}

bool vpu_pictures_waiting(void) {
    return picture.asked;
}

void vpu_pictures_geometry(uint32_t *width, uint32_t *height, uint32_t *stride, uint32_t *count) {
    *width = frames.size.stride, *height = showing.rows, *stride = frames.size.stride, *count = frames.shown_count;
}

void vpu_pictures_end(void) {
    if (showing.up != 0 && screen != NULL) {
        screen->hide();
    }
    showing.up = 0;
}

void vpu_pictures_be_patient_for(uint64_t ns) {
    picture.patience_ns = ns != 0 && ns < PICTURE_LIMIT_NS ? ns : PICTURE_LIMIT_NS;
}

int vpu_pictures_begin(void) {
    struct vpu_stream s;
    int rc;
    vpu_session_stream(&s);
    picture.asked = false;
    showing.up = 0, showing.rows = s.height - s.crop_bottom - s.crop_top;
    rc = s.rc != KERR_OK ? s.rc : make_the_frames(&s);
    return rc != KERR_OK ? rc : register_the_frames(&s);
}

/* The result of the picture command that just ended. */
static int take_the_result(struct vpu_step *out) {
    uint32_t decoded, display;
    vpu_wr(A_REPORT_BASE, 0);
    vpu_wr(A_REPORT_SIZE, 0);
    vpu_wr(A_REPORT_PARAM, BYTES_AS_THEY_ARE);
    if (vpu_query(vpu_session_instance(), QUERY_RESULT) != KERR_OK || vpu_cmd_taken(&run.fail) != KERR_OK) {
        return KERR_IO;
    }
    decoded = vpu_rd(R_DECODED_INDEX), display = vpu_rd(R_DISPLAY_INDEX);
    run.errors += vpu_rd(R_DECODED_OK) != 1u ? 1u : 0u;
    run.decoded += decoded < FRAMES_MAX ? 1u : 0u;
    run.no_frame += decoded == INDEX_NO_FRAME ? 1u : 0u;
    out->frame = display < frames.shown_count, out->index = display, out->ended = display == INDEX_END;
    if (vpu_query(vpu_session_instance(), QUERY_READ_POINTER) == KERR_OK) {
        vpu_session_read_at(vpu_rd(R_READ_POINTER));
    }
    return KERR_OK;
}

int vpu_pictures_step(struct vpu_step *out) {
    int rc = decode_one();
    *out = (struct vpu_step){0};
    return rc != KERR_OK ? rc : take_the_result(out);
}

/* ── the measuring runs ────────────────────────────────────────────────── */

static struct {
    uint8_t *bytes;
    uint32_t size, fed;
    bool play;
    uint64_t from, interval_ns;
} film;

/* More of the file to the session, and the unit told. */
static int feed_the_film(bool tell) {
    uint32_t n = vpu_session_push(film.bytes + film.fed, film.size - film.fed);
    bool last = film.fed != film.size && film.fed + n == film.size;
    film.fed += n;
    if (last) {
        vpu_session_end_of_stream();
    }
    return tell && (n != 0 || last) ? vpu_session_tell() : KERR_OK;
}

/* The frame at its time by the stream's rate; how late it went up is counted. */
static void play_a_frame(uint32_t index) {
    uint64_t due, now;
    if (run.shown == 0) {
        film.from = timer_ns(); /* the film's clock starts with its first frame */
    }
    due = film.from + (uint64_t)run.shown * film.interval_ns;
    (void)sched_sleep_until(due);
    now = timer_ns();
    (void)vpu_pictures_put_up(index);
    if (now > due + film.interval_ns) {
        uint32_t ms = (uint32_t)((now - due) / 1000000ull);
        run.late++, run.late_worst_ms = ms > run.late_worst_ms ? ms : run.late_worst_ms;
    }
}

/* A frame of a run: played, or summed when it is one of the chosen and given back. */
static void take_a_frame(uint32_t index) {
    if (film.play) {
        play_a_frame(index);
    } else {
        for (uint32_t i = 0; i < VPU_SUMS; i++) {
            if (run.shown == sum_at[i]) {
                run.sum_at[i] = run.shown, run.sum[i] = sum_of_frame(index, showing.rows);
            }
        }
        vpu_pictures_give_back(index);
    }
    run.shown++;
}

/* Pictures until the stream ends, the limit is reached or a command fails. */
static int decode_them_all(uint32_t limit) {
    struct vpu_step step = {0};
    int rc = KERR_OK;
    while (!step.ended && rc == KERR_OK && (limit == 0 || run.shown < limit)) {
        rc = feed_the_film(true);
        rc = rc != KERR_OK ? rc : vpu_pictures_step(&step);
        if (rc == KERR_AGAIN) {
            rc = KERR_OK; /* it asked for more of the stream: the next turn feeds it */
        } else if (rc == KERR_OK && step.frame) {
            take_a_frame(step.index);
        }
    }
    return rc;
}

/* The file read, a session started on its beginning, its header and frames. */
static int open_the_film(const char *path, bool play) {
    struct vpu_stream s;
    int rc = xfsmount_read_file(path, 64u * 1024u * 1024u, &film.bytes, &film.size);
    film.fed = 0, film.play = play && screen != NULL;
    vpu_pictures_be_patient_for(0);
    rc = rc != KERR_OK ? rc : vpu_session_start();
    rc = rc != KERR_OK ? rc : feed_the_film(false);
    rc = rc != KERR_OK ? rc : vpu_session_header();
    rc = rc != KERR_OK ? rc : vpu_pictures_begin();
    vpu_session_stream(&s); /* H.264 gives its rate in fields, two a frame */
    film.interval_ns = s.rate_num != 0 && s.rate_den != 0 ? 2000000000ull * s.rate_den / s.rate_num : 33333333ull;
    return rc;
}

int vpu_pictures_run(const char *path, uint32_t limit, bool play) {
    uint64_t from;
    run = (struct vpu_run){0};
    run.rc = open_the_film(path, play);
    from = timer_ns();
    run.rc = run.rc != KERR_OK ? run.rc : decode_them_all(limit);
    run.wall_ms = (uint32_t)((timer_ns() - from) / 1000000ull);
    vpu_pictures_end();
    vpu_session_close();
    kfree(film.bytes);
    film.bytes = NULL;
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
                      film.play ? "yes" : "no", run.late, run.late_worst_ms);
    for (uint32_t i = 0; i < VPU_SUMS && n < room; i++) {
        n += kfmt_snprintf(out + n, room - n, "run_sum_%u: 0x%x\n", sum_at[i], run.sum[i]);
    }
    return n < room ? (uint32_t)n : room;
}
