#include "core/kmsfb.h"

#include <stddef.h>

#include "core/errno.h"

#define PAGE_BYTES 4096u
#define U32_MAX 0xffffffffu

#define FOURCC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define XRGB8888 FOURCC('X', 'R', '2', '4')
#define ARGB8888 FOURCC('A', 'R', '2', '4')

/* The card's limits (core/kms.c tells the same in GETRESOURCES). */
#define MIN_SIDE 1u
#define MAX_WIDTH 1920u
#define MAX_HEIGHT 1080u

#define KNOWN_FB_FLAGS (KMSFB_FLAG_INTERLACED | KMSFB_FLAG_MODIFIERS)
#define MOD_LINEAR 0u

/* ── dumb buffers ──────────────────────────────────────────────────────── */

static uint64_t round_up(uint64_t v, uint64_t to) {
    return (v + to - 1u) / to * to;
}

int32_t kmsfb_dumb_geometry(struct kmsfb_dumb *d) {
    uint32_t cpp;
    uint64_t pitch, size;
    d->handle = 0;
    d->pitch = 0;
    d->size = 0;
    if (d->width == 0u || d->height == 0u || d->bpp == 0u || d->bpp > U32_MAX - 8u) {
        return KERR_INVAL;
    }
    cpp = (d->bpp + 7u) / 8u;
    if (cpp > U32_MAX / d->width || d->height > U32_MAX / (cpp * d->width)) {
        return KERR_INVAL;
    }
    pitch = round_up((uint64_t)cpp * d->width, KMSFB_PITCH_ALIGN);
    size = round_up(pitch * d->height, PAGE_BYTES);
    if (pitch > U32_MAX || size == 0u) {
        return KERR_INVAL;
    }
    if (size > KMSFB_MAX_BYTES) {
        return KERR_NOMEM;
    }
    d->pitch = (uint32_t)pitch;
    d->size = size;
    return KERR_OK;
}

/* ── formats ───────────────────────────────────────────────────────────── */

/* Whether the plane shows this format (XRGB8888, ARGB8888). */
static bool kmsfb_format_shown(uint32_t fourcc) {
    return fourcc == XRGB8888 || fourcc == ARGB8888;
}

/* Bytes a pixel of a format this card knows, 0 for one it does not. Linux
 * knows many more; every one of them is refused here as there (EINVAL),
 * by a later check. */
static uint32_t cpp_of(uint32_t fourcc) {
    return kmsfb_format_shown(fourcc) ? 4u : 0u;
}

/* ── framebuffers ──────────────────────────────────────────────────────── */

/* The flags, and the size against the card's limits. */
static int32_t check_frame(const struct kmsfb_cmd2 *r) {
    if ((r->flags & ~KNOWN_FB_FLAGS) != 0u) {
        return KERR_INVAL;
    }
    if (r->width < MIN_SIDE || r->width > MAX_WIDTH || r->height < MIN_SIDE || r->height > MAX_HEIGHT) {
        return KERR_INVAL;
    }
    return cpp_of(r->pixel_format) == 0u ? KERR_INVAL : KERR_OK;
}

/* The one plane of the format: a handle, a pitch that holds a line, a
 * picture that fits 32 bits of offset, and a modifier only with the flag. */
static int32_t check_plane(const struct kmsfb_cmd2 *r) {
    uint64_t min_pitch = (uint64_t)r->width * cpp_of(r->pixel_format);
    if (r->handles[0] == 0u) {
        return KERR_INVAL;
    }
    if (min_pitch > U32_MAX || (uint64_t)r->height * r->pitches[0] + r->offsets[0] > U32_MAX) {
        return KERR_RANGE;
    }
    if (r->pitches[0] < min_pitch) {
        return KERR_INVAL;
    }
    return r->modifier[0] != 0u && (r->flags & KMSFB_FLAG_MODIFIERS) == 0u ? KERR_INVAL : KERR_OK;
}

/* Planes 1 to 3: no modifier ever; with the modifiers flag nothing at all
 * (a program from before it may leave the rest unset). */
static int32_t check_unused_planes(const struct kmsfb_cmd2 *r) {
    for (uint32_t i = 1; i < 4u; i++) {
        bool modifiers = (r->flags & KMSFB_FLAG_MODIFIERS) != 0u;
        if (r->modifier[i] != 0u ||
            (modifiers && (r->handles[i] != 0u || r->pitches[i] != 0u || r->offsets[i] != 0u))) {
            return KERR_INVAL;
        }
    }
    return KERR_OK;
}

/* The buffer: there (KERR_NOENT), and holding the last line's last pixel. */
static int32_t check_buffer(const struct kmsfb_cmd2 *r, kmsfb_lookup_fn lookup, void *ctx) {
    uint64_t size = 0;
    uint64_t need = (uint64_t)(r->height - 1u) * r->pitches[0] + (uint64_t)r->width * cpp_of(r->pixel_format) +
                    r->offsets[0];
    if (!lookup(ctx, r->handles[0], &size)) {
        return KERR_NOENT;
    }
    return size < need ? KERR_INVAL : KERR_OK;
}

int32_t kmsfb_check(const struct kmsfb_cmd2 *r, kmsfb_lookup_fn lookup, void *ctx) {
    int32_t rc = check_frame(r);
    rc = rc != KERR_OK ? rc : check_plane(r);
    rc = rc != KERR_OK ? rc : check_unused_planes(r);
    if (rc == KERR_OK && (r->flags & KMSFB_FLAG_MODIFIERS) != 0u && r->modifier[0] != MOD_LINEAR) {
        rc = KERR_INVAL; /* the plane takes linear pictures only (IN_FORMATS) */
    }
    return rc != KERR_OK ? rc : check_buffer(r, lookup, ctx);
}

int32_t kmsfb_from_legacy(const struct kmsfb_cmd *legacy, struct kmsfb_cmd2 *out) {
    *out = (struct kmsfb_cmd2){0};
    if (legacy->bpp == 32u && legacy->depth == 24u) {
        out->pixel_format = XRGB8888;
    } else if (legacy->bpp == 32u && legacy->depth == 32u) {
        out->pixel_format = ARGB8888;
    } else {
        return KERR_INVAL;
    }
    out->width = legacy->width;
    out->height = legacy->height;
    out->handles[0] = legacy->handle;
    out->pitches[0] = legacy->pitch;
    return KERR_OK;
}
