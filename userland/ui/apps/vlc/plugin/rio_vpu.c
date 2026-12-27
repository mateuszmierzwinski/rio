/* rio_vpu — VLC's H.264 decoder on the JH7110's video unit (plan E4.14,
 * E3.9): a VLC "video decoder" module of RIO's own. SPDX-License-Identifier: MIT.
 *
 * VLC gives it a picture's bytes at a time (an access unit, as the file's
 * container holds it); it writes them to /dev/video-decoder as Annex B, one
 * picture a write, and for every frame the unit puts out it queues a
 * stand-in picture that says which frame it is (src/vpu_token.h). rio-vlc
 * shows the frame itself through the GPU when VLC says the stand-in is due.
 * The module's priority is above FFmpeg's: when the unit is not there, is
 * taken, or the stream is not H.264, VLC falls back to FFmpeg by itself.
 *
 * Frames come out of the unit in the order they are shown and the unit says
 * nothing of their times, so the times VLC gave with the pictures are kept
 * sorted and each frame takes the earliest. */
#define MODULE_STRING "rio_vpu"
#define N_(text) (text)

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_codec.h>

#include "vpu_token.h"

#define DEVICE "/dev/video-decoder"
#define TIMES_MAX 64u
#define HELD_MAX 32u
/* Frames asked of the unit for one picture given: one. A picture in is a frame out once the stream runs, and
 * asked for another when it has nothing left to decode the unit answers only after some 40 ms: asking "anything
 * else?" after each frame made 26 frames a second of a 30-frame film. More are asked for only when the unit
 * is full (it holds pictures it has not been asked for) and at the stream's end. */
#define FRAMES_A_CALL 1
#define FRAMES_TO_MAKE_ROOM 4
/* Frames out of the unit at once (with VLC, or on the screen). The unit has few to spare beyond what the
 * stream itself needs, and with none left it decodes nothing and its commands pile up until it refuses them:
 * a decoder faster than the film ran dry after 19 frames, all of them waiting in VLC's queue. So a picture is
 * given to the unit only when fewer than this are out; the wait ends when the screen has shown one. With two
 * the next picture was decoded only as the one before went up, and VLC called one in nine late; with three
 * it is six in thirty seconds. */
#define OUT_MOST 3u
#define OUT_WAITS 1000        /* 2 ms each: after two seconds the picture is given anyway (a paused film is not asked for more) */
#define ROOM_WAITS 1000       /* 2 ms each: how long a picture waits for room in the unit before it is dropped */

/* kernel/src/kernel/vpu_node.h */
struct vpu_frame_info {
    uint32_t index, width, height, stride, rate_num, rate_den, ended, reserved;
};
#define VPU_IOC_NEXT 0x80205601u
#define VPU_IOC_DROP 0x40045603u
#define VPU_IOC_END 0x00005604u

struct decoder_sys_t {
    int device;
    uint32_t serial, sequence;
    unsigned length_bytes;     /* bytes of a NAL unit's length in the container's form; 0: the stream is Annex B already */
    uint8_t *header;           /* the parameter sets as Annex B, sent with the first picture */
    size_t header_bytes;
    bool header_sent;
    uint8_t *out;              /* a picture as Annex B */
    size_t out_room;
    struct {
        mtime_t at;
        bool preroll;          /* decoded only to build the next ones on: VLC would throw it away after a seek */
    } times[TIMES_MAX];        /* the times of pictures given and not yet shown, earliest first */
    unsigned times_held;
    vlc_mutex_t lock;          /* held[], held_count: VLC's and rio-vlc's threads give frames back */
    struct {
        uint32_t sequence, index;
        uint32_t uses;         /* VLC's pictures that stand for it (the one queued, and copies of it) */
        bool claimed;          /* rio-vlc has it for the screen */
    } held[HELD_MAX];
    unsigned held_count;
    /* what -vv tells every 150 frames: how the module keeps up */
    mtime_t stats_from;
    unsigned stats_frames, stats_waits, stats_prerolled, stats_no_picture;
    mtime_t spent_writing, spent_asking, spent_on_pictures, spent_inside, entered;
};

/* The unit has one holder: so has this. rio-vlc's "displayed" finds it here. */
static decoder_sys_t *the_decoder;
static uint32_t sessions;

static void give_back(decoder_sys_t *sys, uint32_t index) {
    (void)ioctl(sys->device, VPU_IOC_DROP, &index);
}

/* **Whose a frame is.** Out of the unit it is VLC's, through the stand-in
 * queued for it (and any copy VLC makes of that): `uses`. When VLC says the
 * stand-in is due, rio-vlc claims the frame before that call returns:
 * `claimed`. A frame goes back to the unit when VLC has let every stand-in
 * of it go and nobody claimed it (a picture VLC dropped: late, or before a
 * seek's target), or when rio-vlc says it is done with it. The unit has few
 * frames to spare and stops decoding until one comes back, which is what
 * keeps it level with the screen; a frame that never came back would stop
 * the film (it did, after every seek, until VLC's letting go was heard). */

/* The held frame with this sequence number, or -1. Called with the lock. */
static int held_at(const decoder_sys_t *sys, uint32_t sequence) {
    for (unsigned i = 0; i < sys->held_count; i++) {
        if (sys->held[i].sequence == sequence) {
            return (int)i;
        }
    }
    return -1;
}

/* Held frame `at` back to the unit. Called with the lock. */
static void let_go(decoder_sys_t *sys, unsigned at) {
    give_back(sys, sys->held[at].index);
    memmove(sys->held + at, sys->held + at + 1u, (--sys->held_count - at) * sizeof sys->held[0]);
}

/* The decoder of session `serial`, locked, or NULL: it may have closed, or a seek begun another session. */
static decoder_sys_t *session(uint32_t serial) {
    decoder_sys_t *sys = the_decoder;
    if (sys == NULL) {
        return NULL;
    }
    vlc_mutex_lock(&sys->lock);
    if (sys->serial != serial) {
        vlc_mutex_unlock(&sys->lock);
        return NULL;
    }
    return sys;
}

static void claim(uint32_t serial, uint32_t sequence) {
    decoder_sys_t *sys = session(serial);
    int at = sys != NULL ? held_at(sys, sequence) : -1;
    if (at >= 0) {
        sys->held[at].claimed = true;
    }
    if (sys != NULL) {
        vlc_mutex_unlock(&sys->lock);
    }
}

/* rio-vlc is done with every frame up to `sequence` that it claimed. */
static void displayed(uint32_t serial, uint32_t sequence) {
    decoder_sys_t *sys = session(serial);
    for (unsigned i = 0; sys != NULL && i < sys->held_count;) {
        if (sys->held[i].claimed && sys->held[i].sequence <= sequence) {
            let_go(sys, i);
        } else {
            i++;
        }
    }
    if (sys != NULL) {
        vlc_mutex_unlock(&sys->lock);
    }
}

/* What a stand-in picture carries so that VLC's letting it go is heard. */
struct stand_in {
    picture_context_t context;
    uint32_t serial, sequence;
};

static void stand_in_gone(picture_context_t *context) {
    struct stand_in *s = (struct stand_in *)context;
    decoder_sys_t *sys = session(s->serial);
    int at = sys != NULL ? held_at(sys, s->sequence) : -1;
    if (at >= 0 && --sys->held[at].uses == 0 && !sys->held[at].claimed) {
        let_go(sys, (unsigned)at);
    }
    if (sys != NULL) {
        vlc_mutex_unlock(&sys->lock);
    }
    free(s);
}

static picture_context_t *stand_in_copy(picture_context_t *context) {
    const struct stand_in *from = (const struct stand_in *)context;
    struct stand_in *s = malloc(sizeof *s);
    decoder_sys_t *sys = s != NULL ? session(from->serial) : NULL;
    int at = sys != NULL ? held_at(sys, from->sequence) : -1;
    if (s == NULL) {
        return NULL;
    }
    *s = *from;
    if (at >= 0) {
        sys->held[at].uses++;
    }
    if (sys != NULL) {
        vlc_mutex_unlock(&sys->lock);
    }
    return &s->context;
}

/* ── the stream: the container's form to Annex B ────────────────────────── */

static bool room_for(decoder_sys_t *sys, size_t bytes) {
    uint8_t *more;
    if (bytes <= sys->out_room) {
        return true;
    }
    more = realloc(sys->out, bytes + 65536u);
    if (more == NULL) {
        return false;
    }
    sys->out = more, sys->out_room = bytes + 65536u;
    return true;
}

static size_t start_code(uint8_t *to) {
    static const uint8_t code[4] = {0, 0, 0, 1};
    memcpy(to, code, sizeof code);
    return sizeof code;
}

/* `count` parameter sets from an avcC box at *at, each a 16-bit length and its bytes, as Annex B; false when they run past the end. */
static bool sets_to_annexb(decoder_sys_t *sys, const uint8_t *extra, size_t size, size_t *at, unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        size_t n;
        if (*at + 2u > size) {
            return false;
        }
        n = (size_t)extra[*at] << 8 | extra[*at + 1u];
        *at += 2u;
        if (*at + n > size) {
            return false;
        }
        sys->header_bytes += start_code(sys->header + sys->header_bytes);
        memcpy(sys->header + sys->header_bytes, extra + *at, n);
        sys->header_bytes += n, *at += n;
    }
    return true;
}

/* The stream's parameter sets, from the container's box (avcC) or as they are (Annex B already). */
static bool read_the_header(decoder_sys_t *sys, const uint8_t *extra, size_t size) {
    size_t at = 6;
    sys->header = malloc(size * 2u + 16u); /* a start code is two bytes longer than a length */
    if (sys->header == NULL) {
        return false;
    }
    if (size < 7u || extra[0] != 1u) {
        memcpy(sys->header, extra, size);
        sys->header_bytes = size, sys->length_bytes = 0;
        return true;
    }
    sys->length_bytes = (extra[4] & 3u) + 1u;
    if (!sets_to_annexb(sys, extra, size, &at, extra[5] & 0x1fu) || at >= size) {
        return false;
    }
    at++;
    return sets_to_annexb(sys, extra, size, &at, extra[at - 1u]);
}

/* A picture's bytes as Annex B into sys->out, the header before the first; 0 when it cannot be. */
static size_t to_annexb(decoder_sys_t *sys, const uint8_t *in, size_t size) {
    size_t n = 0, at = 0;
    if (!room_for(sys, sys->header_bytes + size + size / 2u + 8u)) {
        return 0;
    }
    if (!sys->header_sent) {
        memcpy(sys->out, sys->header, sys->header_bytes);
        n = sys->header_bytes;
    }
    if (sys->length_bytes == 0) {
        memcpy(sys->out + n, in, size);
        return n + size;
    }
    while (at + sys->length_bytes <= size) {
        size_t nal = 0;
        for (unsigned i = 0; i < sys->length_bytes; i++) {
            nal = nal << 8 | in[at++];
        }
        if (nal > size - at || !room_for(sys, n + nal + 8u)) {
            return 0;
        }
        n += start_code(sys->out + n);
        memcpy(sys->out + n, in + at, nal);
        n += nal, at += nal;
    }
    return n;
}

/* ── times ──────────────────────────────────────────────────────────────── */

static void keep_time(decoder_sys_t *sys, mtime_t t, bool preroll) {
    unsigned at = sys->times_held;
    if (t <= VLC_TS_INVALID || sys->times_held == TIMES_MAX) {
        return;
    }
    while (at > 0 && sys->times[at - 1u].at > t) {
        sys->times[at] = sys->times[at - 1u];
        at--;
    }
    sys->times[at].at = t, sys->times[at].preroll = preroll;
    sys->times_held++;
}

/* The earliest time kept, taken; *preroll says whether its picture was one VLC only wants decoded. */
static mtime_t earliest_time(decoder_sys_t *sys, bool *preroll) {
    mtime_t t = sys->times_held != 0 ? sys->times[0].at : VLC_TS_INVALID;
    *preroll = sys->times_held != 0 && sys->times[0].preroll;
    if (sys->times_held != 0) {
        memmove(sys->times, sys->times + 1, (--sys->times_held) * sizeof sys->times[0]);
    }
    return t;
}

/* A frame is out with VLC through one stand-in. A full table gives its oldest back unasked: that would be a
 * leak, and a wrong picture for a moment is better than a film that stands. Called with the lock. */
static void hold(decoder_sys_t *sys, uint32_t sequence, uint32_t index) {
    if (sys->held_count == HELD_MAX) {
        let_go(sys, 0);
    }
    sys->held[sys->held_count].sequence = sequence, sys->held[sys->held_count].index = index;
    sys->held[sys->held_count].uses = 1, sys->held[sys->held_count].claimed = false;
    sys->held_count++;
}

/* ── frames out ─────────────────────────────────────────────────────────── */

/* A frame of the unit as a stand-in picture in VLC's queue; given back at once when VLC has no picture for it. */
static void queue_frame(decoder_t *dec, const struct vpu_frame_info *info) {
    decoder_sys_t *sys = dec->p_sys;
    struct vpu_token token = {.magic = VPU_TOKEN_MAGIC, .serial = sys->serial, .sequence = ++sys->sequence,
                              .index = info->index, .width = info->width, .height = info->height, .stride = info->stride,
                              .device = sys->device, .claim = claim, .displayed = displayed};
    struct stand_in *gone = malloc(sizeof *gone);
    bool preroll = false;
    mtime_t date = earliest_time(sys, &preroll), began = mdate();
    picture_t *pic = !preroll && decoder_UpdateVideoFormat(dec) == 0 ? decoder_NewPicture(dec) : NULL;
    sys->spent_on_pictures += mdate() - began;
    sys->stats_prerolled += preroll, sys->stats_no_picture += !preroll && pic == NULL;
    if (++sys->stats_frames % 150u == 0u) {
        msg_Dbg(dec, "150 frames in %lld ms: %u waits for room, %u before a seek's target, %u VLC had no picture for; %u out; "
                     "in the module %lld ms (writing %lld, asking the unit %lld, VLC's pictures %lld)",
                (long long)((mdate() - sys->stats_from) / 1000), sys->stats_waits, sys->stats_prerolled, sys->stats_no_picture,
                sys->held_count, (long long)(sys->spent_inside / 1000), (long long)(sys->spent_writing / 1000),
                (long long)(sys->spent_asking / 1000), (long long)(sys->spent_on_pictures / 1000));
        sys->stats_from = mdate(), sys->stats_waits = sys->stats_prerolled = sys->stats_no_picture = 0;
        sys->spent_inside = sys->spent_writing = sys->spent_asking = sys->spent_on_pictures = 0;
    }
    if (gone == NULL || pic == NULL || (size_t)pic->p[0].i_pitch * (size_t)pic->p[0].i_lines < sizeof token) {
        give_back(sys, info->index);
        if (pic != NULL) {
            picture_Release(pic);
        }
        free(gone);
        return;
    }
    *gone = (struct stand_in){{stand_in_gone, stand_in_copy}, token.serial, token.sequence};
    memset(pic->p[0].p_pixels, 0, (size_t)pic->p[0].i_pitch * (size_t)pic->p[0].i_lines);
    memcpy(pic->p[0].p_pixels, &token, sizeof token);
    pic->date = date;
    pic->b_progressive = true;
    vlc_mutex_lock(&sys->lock);
    hold(sys, token.sequence, info->index);
    vlc_mutex_unlock(&sys->lock);
    pic->context = &gone->context; /* after the frame is held: VLC may let the picture go at once */
    decoder_QueueVideo(dec, pic);
}

/* The frames the unit has ready, a few at most; how many came. */
static int take_frames(decoder_t *dec, int most) {
    struct vpu_frame_info info;
    int came = 0;
    mtime_t began = mdate();
    while (came < most && ioctl(dec->p_sys->device, VPU_IOC_NEXT, &info) == 0 && !info.ended) {
        dec->p_sys->spent_asking += mdate() - began;
        queue_frame(dec, &info);
        came++;
        began = mdate();
    }
    dec->p_sys->spent_asking += mdate() - began;
    return came;
}

/* Waits until the unit has a frame to spare for the next picture. */
static void wait_for_a_frame_back(decoder_sys_t *sys) {
    for (int waits = 0; waits < OUT_WAITS; waits++) {
        unsigned out;
        vlc_mutex_lock(&sys->lock);
        out = sys->held_count;
        vlc_mutex_unlock(&sys->lock);
        if (out < OUT_MOST) {
            return;
        }
        sys->stats_waits++;
        msleep(2000);
    }
}

/* One picture from VLC: written whole (the device takes a write whole or not at all), frames taken while it waits for room. */
static int Decode(decoder_t *dec, block_t *block) {
    decoder_sys_t *sys = dec->p_sys;
    size_t bytes;
    bool written = false;
    if (block == NULL) {
        (void)ioctl(sys->device, VPU_IOC_END);
        (void)take_frames(dec, FRAMES_TO_MAKE_ROOM);
        return VLCDEC_SUCCESS;
    }
    sys->entered = mdate();
    wait_for_a_frame_back(sys);
    bytes = to_annexb(sys, block->p_buffer, block->i_buffer);
    for (int waits = 0; bytes != 0 && !written && waits < ROOM_WAITS; waits++) {
        mtime_t began = mdate();
        written = write(sys->device, sys->out, bytes) == (ssize_t)bytes;
        sys->spent_writing += mdate() - began;
        if (!written && take_frames(dec, FRAMES_TO_MAKE_ROOM) == 0) {
            sys->stats_waits++;
            msleep(2000); /* no room and no frame: VLC still holds the frames that would make room */
        }
    }
    if (written) {
        sys->header_sent = true;
        keep_time(sys, block->i_pts > VLC_TS_INVALID ? block->i_pts : block->i_dts,
                  (block->i_flags & BLOCK_FLAG_PREROLL) != 0);
        (void)take_frames(dec, FRAMES_A_CALL);
    }
    block_Release(block);
    sys->spent_inside += mdate() - sys->entered;
    return VLCDEC_SUCCESS;
}

/* A new session of the unit: after a seek nothing of the old stream may be decoded on. */
static bool open_the_unit(decoder_sys_t *sys) {
    sys->device = open(DEVICE, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    sys->serial = ++sessions, sys->sequence = 0;
    sys->header_sent = false, sys->times_held = 0, sys->held_count = 0;
    return sys->device >= 0;
}

static void Flush(decoder_t *dec) {
    decoder_sys_t *sys = dec->p_sys;
    vlc_mutex_lock(&sys->lock);
    close(sys->device); /* the session ends: its frames are nobody's */
    if (!open_the_unit(sys)) {
        msg_Err(dec, "the video unit would not open again after a seek: %s", vlc_strerror_c(errno));
    }
    vlc_mutex_unlock(&sys->lock);
}

static void Close(vlc_object_t *object) {
    decoder_t *dec = (decoder_t *)object;
    decoder_sys_t *sys = dec->p_sys;
    the_decoder = NULL;
    if (sys->device >= 0) {
        close(sys->device);
    }
    vlc_mutex_destroy(&sys->lock);
    free(sys->header);
    free(sys->out);
    free(sys);
}

static int Open(vlc_object_t *object) {
    decoder_t *dec = (decoder_t *)object;
    decoder_sys_t *sys;
    if (dec->fmt_in.i_codec != VLC_CODEC_H264 || the_decoder != NULL || (sys = calloc(1, sizeof *sys)) == NULL) {
        return VLC_EGENERIC;
    }
    vlc_mutex_init(&sys->lock);
    dec->p_sys = sys;
    if (!read_the_header(sys, dec->fmt_in.p_extra, (size_t)dec->fmt_in.i_extra) || !open_the_unit(sys)) {
        msg_Dbg(dec, "the video unit is not used: %s", vlc_strerror_c(errno));
        sys->device = sys->device > 0 ? sys->device : -1;
        Close(object);
        return VLC_EGENERIC;
    }
    dec->fmt_out.i_codec = VLC_CODEC_BGRA;
    dec->fmt_out.video = dec->fmt_in.video;
    dec->fmt_out.video.i_chroma = VLC_CODEC_BGRA;
    dec->fmt_out.video.i_width = dec->fmt_out.video.i_visible_width = VPU_TOKEN_SIDE;
    dec->fmt_out.video.i_height = dec->fmt_out.video.i_visible_height = VPU_TOKEN_SIDE;
    dec->fmt_out.video.i_x_offset = dec->fmt_out.video.i_y_offset = 0;
    dec->fmt_out.video.i_sar_num = dec->fmt_out.video.i_sar_den = 1;
    dec->pf_decode = Decode;
    dec->pf_flush = Flush;
    the_decoder = sys;
    msg_Info(dec, "H.264 decoded by the video unit (%s)", DEVICE);
    return VLC_SUCCESS;
}

vlc_module_begin()
    set_shortname("RIO video unit")
    set_description("H.264 on the JH7110's video unit (RIO)")
    set_category(CAT_INPUT)
    set_subcategory(SUBCAT_INPUT_VCODEC)
    set_capability("video decoder", 800)
    set_callbacks(Open, Close)
vlc_module_end()
