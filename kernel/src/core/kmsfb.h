/* kmsfb — dumb buffers' geometry and framebuffers' checks for the display
 * card (plan E2.8, docs/gpu/display-plan.md §4).
 *
 * Pure, so it is host-tested. A program asks for a dumb buffer by width,
 * height and bits a pixel, and is told its pitch and size; it then makes a
 * framebuffer of a buffer by format, pitch and offset. Every refusal is
 * Linux's for the same request, in Linux's order, so a program meets the
 * same error code for the same mistake (refs/minikern: kms_test against
 * vkms). The checks are written from what Linux answers and from drm_mode.h
 * (MIT); nothing is taken from its DRM core (GPL).
 */
#ifndef MINIKERN_CORE_KMSFB_H
#define MINIKERN_CORE_KMSFB_H

#include <stdbool.h>
#include <stdint.h>

#define KMSFB_PITCH_ALIGN 64u      /* bytes: what the DC8200 fetches a line in */
#define KMSFB_MAX_BYTES (32u << 20) /* one dumb buffer: 32 MiB, from the 64 MiB pool */

/* drm_mode_create_dumb. */
struct kmsfb_dumb {
    uint32_t height, width, bpp, flags;
    uint32_t handle, pitch;
    uint64_t size;
};

/* drm_mode_fb_cmd2 (ADDFB2). */
struct kmsfb_cmd2 {
    uint32_t fb_id, width, height, pixel_format, flags;
    uint32_t handles[4], pitches[4], offsets[4];
    uint64_t modifier[4];
};

/* drm_mode_fb_cmd (ADDFB, the older form). */
struct kmsfb_cmd {
    uint32_t fb_id, width, height, pitch, bpp, depth, handle;
};

#define KMSFB_FLAG_INTERLACED 1u
#define KMSFB_FLAG_MODIFIERS 2u

/* The geometry of a dumb buffer: refuses what cannot be one (a zero size, a
 * size that overflows), then gives its pitch — the bytes of a line, aligned —
 * and its size, whole pages. KERR_INVAL for the refusals; KERR_NOMEM past
 * KMSFB_MAX_BYTES. Clears handle, pitch and size first, as Linux does. */
int32_t kmsfb_dumb_geometry(struct kmsfb_dumb *d);

/* Where a framebuffer's handle lives, for the size check: the size of the
 * buffer `handle` names, or false for none. */
typedef bool (*kmsfb_lookup_fn)(void *ctx, uint32_t handle, uint64_t *size);

/* ADDFB2's checks, in Linux's order: flags, the size against the card's
 * limits, the format, each plane's handle, pitch and modifier, the planes
 * past the format's, the format against the primary plane's, the handle
 * (KERR_NOENT when nothing is there), and the buffer's size. KERR_INVAL or
 * KERR_RANGE otherwise. */
int32_t kmsfb_check(const struct kmsfb_cmd2 *r, kmsfb_lookup_fn lookup, void *ctx);

/* ADDFB's request as ADDFB2's: bpp and depth to a format (32/24 XRGB8888,
 * 32/32 ARGB8888); KERR_INVAL for any other pair. */
int32_t kmsfb_from_legacy(const struct kmsfb_cmd *legacy, struct kmsfb_cmd2 *out);

/* Whether the plane shows this format (XRGB8888, ARGB8888). */
bool kmsfb_format_shown(uint32_t fourcc);

#endif
