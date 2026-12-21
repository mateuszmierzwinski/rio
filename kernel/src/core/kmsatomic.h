/* kmsatomic — the display card's state, and an atomic commit's checks (plan
 * E2.9, docs/gpu/display-plan.md §4).
 *
 * Pure, so it is host-tested. A commit is a list of (object, property,
 * value) set one by one on a copy of the state, then the copy is checked as
 * a whole against the old one; only a copy that passes becomes the state.
 * The refusals are Linux's for the same commit (kms_test against vkms):
 * ENOENT for an object or a property that is not there, EINVAL for a value
 * out of range, a framebuffer that is not there, a modeset without
 * ALLOW_MODESET; ENOSPC for a source outside its framebuffer; ERANGE for a
 * plane that scales or does not cover the whole CRTC (the primary plane
 * here, as vkms', neither scales nor moves). The display shows one mode, the
 * one it runs (minikern.hdmi=): a commit asking for another is EINVAL.
 */
#ifndef MINIKERN_CORE_KMSATOMIC_H
#define MINIKERN_CORE_KMSATOMIC_H

#include <stdbool.h>
#include <stdint.h>

#include "core/kms.h"

struct kms_plane_state {
    uint32_t fb;   /* framebuffer id, 0: none */
    uint32_t crtc; /* 0: none */
    int64_t crtc_x, crtc_y;
    uint64_t crtc_w, crtc_h;
    uint64_t src_x, src_y, src_w, src_h; /* 16.16 */
    int64_t in_fence;                     /* a sync file descriptor, -1: none */
};

struct kms_crtc_state {
    bool enable; /* a mode is set */
    bool active;
    bool vrr;
    uint64_t out_fence_ptr; /* where the commit's sync file descriptor goes, 0: none */
};

struct kms_state {
    struct kms_plane_state plane;
    struct kms_crtc_state crtc;
    uint32_t connector_crtc;
};

#define KMS_ATOMIC_PAGE_FLIP_EVENT 0x0001u
#define KMS_ATOMIC_PAGE_FLIP_ASYNC 0x0002u
#define KMS_ATOMIC_TEST_ONLY 0x0100u
#define KMS_ATOMIC_NONBLOCK 0x0200u
#define KMS_ATOMIC_ALLOW_MODESET 0x0400u

/* What the kernel answers about the objects a commit names. */
struct kms_atomic_ports {
    void *ctx;
    /* A framebuffer the client may use: its size, or false. */
    bool (*fb)(void *ctx, uint32_t id, uint32_t *width, uint32_t *height);
    /* A blob holding a mode: its mode, or false. */
    bool (*mode_blob)(void *ctx, uint32_t id, struct kms_modeinfo *out);
};

/* The state the console leaves: its picture on the whole mode, shown. */
void kms_state_console(struct kms_state *s, uint32_t width, uint32_t height);

/* The flags alone: EINVAL for an unknown one, async flips (not offered),
 * and an event with a test. */
int32_t kms_atomic_flags(uint32_t flags);

/* One value set on the copy `s`. `current` is the mode the display runs:
 * MODE_ID must name a blob holding it. */
int32_t kms_atomic_set(struct kms_state *s, uint32_t obj, uint32_t prop, uint64_t value,
                       const struct display_timing *current, const struct kms_atomic_ports *p);

/* Whether going from `old` to `now` is a modeset: the CRTC on or off, its
 * mode set or cleared, the connector moved. */
bool kms_atomic_is_modeset(const struct kms_state *old, const struct kms_state *now);

/* The copy as a whole, against the old state, with the commit's flags. */
int32_t kms_atomic_check(const struct kms_state *old, const struct kms_state *now, uint32_t flags,
                         const struct display_timing *current, const struct kms_atomic_ports *p);

#endif
