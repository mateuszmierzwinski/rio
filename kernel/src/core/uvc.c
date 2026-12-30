/* uvc — see uvc.h. */
#include "core/uvc.h"

#include <stddef.h>

#include "core/errno.h"

#define DT_CONFIGURATION 2u
#define DT_INTERFACE 4u
#define DT_ENDPOINT 5u
#define DT_CS_INTERFACE 0x24u
#define CLASS_VIDEO 14u
#define SUBCLASS_STREAMING 2u
#define SUBCLASS_CONTROL 1u
#define VC_INPUT_TERMINAL 2u
#define TERMINAL_CAMERA 0x0201u
#define CAMERA_AE_PRIORITY 0x04u /* bit 2 of the camera terminal's controls */
#define VS_FORMAT_UNCOMPRESSED 4u
#define VS_FRAME_UNCOMPRESSED 5u
#define VS_FORMAT_MJPEG 6u
#define VS_FRAME_MJPEG 7u
#define EP_ISOCHRONOUS 1u
#define HEADER_FID 0x01u
#define HEADER_EOF 0x02u
#define HEADER_ERROR 0x40u

/* The walk's state: which interface it is in, and the format the frames that follow belong to. */
struct walk {
    bool control; /* inside the VideoControl interface */
    bool streaming;
    uint8_t setting;
    uint8_t format, format_index;
};

static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
    return le16(p) | (le16(p + 2) << 16);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

/* A format descriptor: YUY2 by its GUID's first four letters, or MJPEG; any other is passed over with its frames. */
static void take_format(struct walk *w, const uint8_t *d, uint32_t n) {
    bool yuy2 = d[2] == VS_FORMAT_UNCOMPRESSED && n >= 9u && d[5] == 'Y' && d[6] == 'U' && d[7] == 'Y' && d[8] == '2';
    w->format = d[2] == VS_FORMAT_MJPEG ? UVC_MJPEG : (yuy2 ? UVC_YUY2 : 0u);
    w->format_index = n >= 4u ? d[3] : 0u;
}

/* The frame's listed intervals, shortest first as cameras list them; a
 * continuous range (type 0) gives its shortest and longest. */
static void take_intervals(struct uvc_frame *f, const uint8_t *d, uint32_t n) {
    uint32_t listed = d[25] == 0 ? 2u : d[25];
    for (uint32_t i = 0; i < listed && f->intervals < UVC_INTERVALS && 30u + 4u * i <= n; i++) {
        uint32_t v = le32(d + 26u + 4u * i);
        if (v != 0) {
            f->interval[f->intervals++] = v;
        }
    }
}

static void take_frame(const struct walk *w, const uint8_t *d, uint32_t n, struct uvc_camera *c) {
    struct uvc_frame *f = &c->frame[c->frames < UVC_FRAMES ? c->frames : 0];
    if (w->format == 0 || n < 26u || c->frames == UVC_FRAMES) {
        return;
    }
    *f = (struct uvc_frame){.format = w->format, .format_index = w->format_index, .frame_index = d[3],
                            .width = (uint16_t)le16(d + 5), .height = (uint16_t)le16(d + 7), .max_bytes = le32(d + 17)};
    take_intervals(f, d, n);
    c->frames += f->width != 0 && f->height != 0 && f->intervals != 0 ? 1u : 0u;
}

static void take_endpoint(const struct walk *w, const uint8_t *d, uint32_t n, struct uvc_camera *c) {
    uint32_t size = n >= 7u ? le16(d + 4) : 0u;
    if (n < 7u || (d[3] & 3u) != EP_ISOCHRONOUS || (d[2] & 0x80u) == 0 || (size & 0x7ffu) == 0 || c->alts == UVC_ALTS) {
        return;
    }
    c->alt[c->alts++] = (struct uvc_alt){.setting = w->setting, .endpoint = d[2], .max_packet = (uint16_t)(size & 0x7ffu),
                                         .transactions = (uint8_t)(((size >> 11) & 3u) + 1u), .b_interval = d[6]};
}

/* One descriptor of the walk. */
static void take(struct walk *w, const uint8_t *d, uint32_t n, struct uvc_camera *c) {
    if (d[1] == DT_INTERFACE && n >= 9u) {
        w->control = d[5] == CLASS_VIDEO && d[6] == SUBCLASS_CONTROL;
        c->control_interface = w->control ? d[2] : c->control_interface;
        w->streaming = d[5] == CLASS_VIDEO && d[6] == SUBCLASS_STREAMING && (c->frames == 0 || d[2] == c->interface);
        w->setting = d[3];
        c->interface = w->streaming && c->frames == 0 ? d[2] : c->interface;
    } else if (w->streaming && d[1] == DT_CS_INTERFACE && n >= 3u && (d[2] == VS_FORMAT_UNCOMPRESSED || d[2] == VS_FORMAT_MJPEG)) {
        take_format(w, d, n);
    } else if (w->streaming && d[1] == DT_CS_INTERFACE && n >= 3u && (d[2] == VS_FRAME_UNCOMPRESSED || d[2] == VS_FRAME_MJPEG)) {
        take_frame(w, d, n, c);
    } else if (w->streaming && d[1] == DT_ENDPOINT) {
        take_endpoint(w, d, n, c);
    } else if (w->control && d[1] == DT_CS_INTERFACE && n >= 16u && d[2] == VC_INPUT_TERMINAL && le16(d + 4) == TERMINAL_CAMERA) {
        c->camera_terminal = d[3];
        c->exposure_priority = d[14] != 0 && (d[15] & CAMERA_AE_PRIORITY) != 0; /* bControlSize, then the controls */
    }
}

int uvc_parse(const uint8_t *bytes, uint32_t len, struct uvc_camera *out) {
    struct walk w = {0};
    uint32_t total = len >= 9u ? le16(bytes + 2) : 0u;
    if (len < 9u || bytes[0] < 9u || bytes[1] != DT_CONFIGURATION || total < 9u) {
        return KERR_INVAL;
    }
    *out = (struct uvc_camera){.configuration = bytes[5]};
    total = total < len ? total : len;
    for (uint32_t at = bytes[0]; at + 2u <= total;) {
        uint32_t n = bytes[at];
        if (n < 2u || at + n > total) {
            break; /* a descriptor shorter than its header, or one that runs past the end */
        }
        take(&w, bytes + at, n, out);
        at += n;
    }
    return out->frames != 0 && out->alts != 0 ? KERR_OK : KERR_NOENT;
}

const struct uvc_frame *uvc_frame_of(const struct uvc_camera *c, uint8_t format, uint16_t width, uint16_t height) {
    for (uint32_t i = 0; i < c->frames; i++) {
        if (c->frame[i].format == format && c->frame[i].width == width && c->frame[i].height == height) {
            return &c->frame[i];
        }
    }
    return NULL;
}

uint32_t uvc_interval_for(const struct uvc_frame *f, uint32_t fps) {
    uint32_t wanted = fps != 0 ? 10000000u / fps : 0u, not_faster = 0, slowest = 0;
    for (uint32_t i = 0; i < f->intervals; i++) {
        uint32_t v = f->interval[i];
        not_faster = v >= wanted && (not_faster == 0 || v < not_faster) ? v : not_faster;
        slowest = v > slowest ? v : slowest;
    }
    return not_faster != 0 ? not_faster : slowest;
}

void uvc_probe(const struct uvc_frame *f, uint32_t interval, uint8_t out[UVC_PROBE_BYTES]) {
    for (uint32_t i = 0; i < UVC_PROBE_BYTES; i++) {
        out[i] = 0;
    }
    out[0] = 1; /* bmHint: keep the frame interval as asked */
    out[2] = f->format_index;
    out[3] = f->frame_index;
    put32(out + 4, interval);
}

bool uvc_probe_answer(const uint8_t *in, uint32_t len, uint32_t *max_frame, uint32_t *max_payload) {
    if (in == NULL || len < UVC_PROBE_BYTES) {
        return false;
    }
    *max_frame = le32(in + 18);
    *max_payload = le32(in + 22);
    return *max_frame != 0 && *max_payload != 0;
}

const struct uvc_alt *uvc_alt_for(const struct uvc_camera *c, uint32_t payload, uint32_t transactions) {
    const struct uvc_alt *best = NULL;
    for (uint32_t i = 0; i < c->alts; i++) {
        const struct uvc_alt *a = &c->alt[i];
        uint32_t carries = (uint32_t)a->max_packet * a->transactions;
        if (a->transactions <= transactions && carries >= payload &&
            (best == NULL || carries < (uint32_t)best->max_packet * best->transactions)) {
            best = a;
        }
    }
    return best;
}

/* The picture begun again, for the payload that carries `fid`. */
static void begin(struct uvc_assembler *a, uint8_t fid) {
    a->bytes = 0;
    a->fid = fid;
    a->started = true;
    a->broken = false;
}

/* A word of the machine that may alias anything: what the copy moves at a time. */
typedef unsigned long __attribute__((may_alias)) word_t;
#define WORD sizeof(word_t)

/* Whole words from an aligned `s` to an aligned `d` while `*n` has one,
 * each store made of the `held` bytes carried from the word before and the
 * rest of this one. Returns the bytes still carried (in `*carry`'s low end). */
static void copy_words(uint8_t **d, const uint8_t **s, uint32_t *n, word_t *carry, uint32_t held) {
    for (; *n >= WORD; *n -= WORD, *d += WORD, *s += WORD) {
        word_t w = *(const word_t *)(const void *)*s;
        *(word_t *)(void *)*d = held == 0 ? w : (*carry | (w << (8u * held)));
        *carry = held == 0 ? 0 : (w >> (8u * (WORD - held)));
    }
}

/* `n` bytes from `s` to `d`, a word at a time **whatever the two are aligned
 * to**: a camera's payload starts 12 bytes into its packet and lands
 * wherever the picture has got to, so the two rarely agree, and a copy that
 * falls back to bytes then (as lib/kmem.c's does) held the kernel lock a
 * tenth of every second a camera ran (2026-12-29). Every word read and
 * written is whole, aligned and inside the `n` bytes: the U74 has no
 * unaligned access of its own. Bytes until `d` is aligned; bytes carried
 * until `s` is too; then words, each store joined from two reads. */
static void copy(uint8_t *d, const uint8_t *s, uint32_t n) {
    word_t carry = 0;
    uint32_t held = 0;
    for (; n > 0 && ((unsigned long)d & (WORD - 1u)) != 0; n--) {
        *d++ = *s++;
    }
    for (; n > WORD && ((unsigned long)s & (WORD - 1u)) != 0; n--, held++) {
        carry |= (word_t)*s++ << (8u * held);
    }
    if (((unsigned long)s & (WORD - 1u)) == 0) { /* not when too few bytes were left to reach a word's start */
        copy_words(&d, &s, &n, &carry, held);
    }
    for (; held > 0; held--, carry >>= 8) {
        *d++ = (uint8_t)carry;
    }
    while (n-- > 0) {
        *d++ = *s++;
    }
}

/* The payload's data added; too much for the room breaks the picture. */
static void add(struct uvc_assembler *a, const uint8_t *data, uint32_t n) {
    if (n > a->room - a->bytes) {
        a->broken = true;
        return;
    }
    copy(a->frame + a->bytes, data, n);
    a->bytes += n;
}

bool uvc_take_payload(struct uvc_assembler *a, const uint8_t *payload, uint32_t n) {
    uint32_t header = n >= 2u ? payload[0] : 0u;
    uint8_t fid;
    bool whole;
    if (header < 2u || header > n) {
        a->broken = a->started; /* a header that lies: whatever picture this was part of is not whole */
        return false;
    }
    fid = payload[1] & HEADER_FID;
    if (!a->started || fid != a->fid) {
        a->dropped += a->started ? 1u : 0u; /* the one before never said it ended */
        begin(a, fid);
    }
    a->broken = a->broken || (payload[1] & HEADER_ERROR) != 0;
    add(a, payload + header, n - header);
    if ((payload[1] & HEADER_EOF) == 0) {
        return false;
    }
    whole = !a->broken && a->bytes != 0;
    a->started = false;
    a->pictures += whole ? 1u : 0u;
    a->dropped += whole ? 0u : 1u;
    return whole;
}
