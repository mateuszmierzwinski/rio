#include "core/kmsatomic.h"

#include <stddef.h>

#include "core/errno.h"

#define PROP(p) ((uint32_t)(p) + 1u) /* an id of enum kms_prop */
#define KNOWN_FLAGS                                                                                       \
    (KMS_ATOMIC_PAGE_FLIP_EVENT | KMS_ATOMIC_PAGE_FLIP_ASYNC | KMS_ATOMIC_TEST_ONLY | KMS_ATOMIC_NONBLOCK | \
     KMS_ATOMIC_ALLOW_MODESET)

void kms_state_console(struct kms_state *s, uint32_t width, uint32_t height) {
    *s = (struct kms_state){0};
    s->plane = (struct kms_plane_state){.fb = KMS_ID_CONSOLE_FB, .crtc = KMS_ID_CRTC, .crtc_w = width,
                                        .crtc_h = height, .src_w = (uint64_t)width << 16,
                                        .src_h = (uint64_t)height << 16, .in_fence = -1};
    s->crtc = (struct kms_crtc_state){.enable = true, .active = true};
    s->connector_crtc = KMS_ID_CRTC;
}

int32_t kms_atomic_flags(uint32_t flags) {
    if ((flags & ~KNOWN_FLAGS) != 0u || (flags & KMS_ATOMIC_PAGE_FLIP_ASYNC) != 0u) {
        return KERR_INVAL;
    }
    return (flags & KMS_ATOMIC_TEST_ONLY) != 0u && (flags & KMS_ATOMIC_PAGE_FLIP_EVENT) != 0u ? KERR_INVAL
                                                                                                : KERR_OK;
}

/* A range property's value within its bounds, signed or not. */
static bool in_range(uint32_t prop, uint64_t value) {
    int64_t min = 0, max = 0;
    bool is_signed = false;
    if (!kms_property_range(prop, &min, &max, &is_signed)) {
        return true;
    }
    return is_signed ? (int64_t)value >= min && (int64_t)value <= max
                     : value >= (uint64_t)min && value <= (uint64_t)max;
}

/* Whether blob `id` holds the mode the display runs. */
static bool is_the_mode(uint64_t id, const struct display_timing *current, const struct kms_atomic_ports *p) {
    struct kms_modeinfo want, have;
    if (id > UINT32_MAX || !p->mode_blob(p->ctx, (uint32_t)id, &have)) {
        return false;
    }
    kms_modeinfo_from(current, false, false, &want);
    return have.clock == want.clock && have.hdisplay == want.hdisplay && have.vdisplay == want.vdisplay &&
           have.htotal == want.htotal && have.vtotal == want.vtotal && have.hsync_start == want.hsync_start &&
           have.hsync_end == want.hsync_end && have.vsync_start == want.vsync_start &&
           have.vsync_end == want.vsync_end;
}

static int32_t set_crtc(struct kms_crtc_state *c, uint32_t prop, uint64_t value,
                        const struct display_timing *current, const struct kms_atomic_ports *p) {
    switch (prop) {
    case PROP(KMS_P_ACTIVE):
        c->active = value != 0u;
        return KERR_OK;
    case PROP(KMS_P_MODE_ID):
        c->enable = value != 0u;
        return value == 0u || is_the_mode(value, current, p) ? KERR_OK : KERR_INVAL;
    case PROP(KMS_P_OUT_FENCE_PTR):
        c->out_fence_ptr = value;
        return KERR_OK;
    default: /* VRR_ENABLED */
        c->vrr = value != 0u;
        return KERR_OK;
    }
}

/* Where an unsigned number of the plane's goes: its size on the CRTC, and
 * its source rectangle. */
static uint64_t *unsigned_field(struct kms_plane_state *pl, uint32_t prop) {
    uint64_t *const fields[] = {&pl->crtc_w, &pl->crtc_h, &pl->src_x, &pl->src_y, &pl->src_w, &pl->src_h};
    uint32_t first = PROP(KMS_P_CRTC_W);
    return prop >= first && prop < first + 6u ? fields[prop - first] : NULL;
}

/* A plane's numbers: positions signed, sizes and the source unsigned. The
 * order of enum kms_prop (CRTC_W, CRTC_H, SRC_X, SRC_Y, SRC_W, SRC_H) is the
 * order of the fields above. */
static int32_t set_plane_geometry(struct kms_plane_state *pl, uint32_t prop, uint64_t value) {
    uint64_t *field = unsigned_field(pl, prop);
    if (prop == PROP(KMS_P_CRTC_X)) {
        pl->crtc_x = (int64_t)value;
    } else if (prop == PROP(KMS_P_CRTC_Y)) {
        pl->crtc_y = (int64_t)value;
    } else if (field != NULL) {
        *field = value;
    }
    return KERR_OK;
}

static int32_t set_plane(struct kms_plane_state *pl, uint32_t prop, uint64_t value, const struct kms_atomic_ports *p) {
    uint32_t w = 0, h = 0;
    switch (prop) {
    case PROP(KMS_P_FB_ID):
        pl->fb = (uint32_t)value;
        return value == 0u || (value <= UINT32_MAX && p->fb(p->ctx, (uint32_t)value, &w, &h)) ? KERR_OK : KERR_INVAL;
    case PROP(KMS_P_CRTC_ID):
        pl->crtc = (uint32_t)value;
        return value == 0u || value == KMS_ID_CRTC ? KERR_OK : KERR_INVAL;
    case PROP(KMS_P_IN_FENCE_FD):
        pl->in_fence = (int64_t)value;
        return KERR_OK;
    case PROP(KMS_P_TYPE):
    case PROP(KMS_P_IN_FORMATS):
        return KERR_INVAL; /* immutable */
    default:
        return set_plane_geometry(pl, prop, value);
    }
}

static int32_t set_connector(struct kms_state *s, uint32_t prop, uint64_t value) {
    if (prop == PROP(KMS_P_CRTC_ID)) {
        s->connector_crtc = (uint32_t)value;
        return value == 0u || value == KMS_ID_CRTC ? KERR_OK : KERR_INVAL;
    }
    return prop == PROP(KMS_P_LINK_STATUS) ? KERR_OK : KERR_INVAL; /* DPMS and the immutable ones */
}

int32_t kms_atomic_set(struct kms_state *s, uint32_t obj, uint32_t prop, uint64_t value,
                       const struct display_timing *current, const struct kms_atomic_ports *p) {
    if (obj != KMS_ID_CRTC && obj != KMS_ID_PLANE && obj != KMS_ID_CONNECTOR) {
        return KERR_NOENT;
    }
    if (!kms_object_has_property(obj, prop)) {
        return KERR_NOENT;
    }
    if (!in_range(prop, value)) {
        return KERR_INVAL;
    }
    if (obj == KMS_ID_CRTC) {
        return set_crtc(&s->crtc, prop, value, current, p);
    }
    return obj == KMS_ID_PLANE ? set_plane(&s->plane, prop, value, p) : set_connector(s, prop, value);
}

bool kms_atomic_is_modeset(const struct kms_state *old, const struct kms_state *now) {
    return old->crtc.active != now->crtc.active || old->crtc.enable != now->crtc.enable ||
           old->connector_crtc != now->connector_crtc;
}

/* The plane against its framebuffer and the CRTC: ENOSPC for a source past
 * the picture, ERANGE for scaling, moving or not covering the mode. */
static int32_t check_plane(const struct kms_plane_state *pl, const struct display_timing *current,
                           const struct kms_atomic_ports *p) {
    uint32_t w = 0, h = 0;
    if (pl->fb == 0u) {
        return KERR_OK;
    }
    if (!p->fb(p->ctx, pl->fb, &w, &h)) {
        return KERR_INVAL;
    }
    if (pl->src_w > ((uint64_t)w << 16) || pl->src_h > ((uint64_t)h << 16) ||
        pl->src_x > ((uint64_t)w << 16) - pl->src_w || pl->src_y > ((uint64_t)h << 16) - pl->src_h) {
        return KERR_NOSPC;
    }
    if (pl->src_w != pl->crtc_w << 16 || pl->src_h != pl->crtc_h << 16 || pl->crtc_x != 0 || pl->crtc_y != 0 ||
        pl->crtc_w != current->hactive || pl->crtc_h != current->vactive) {
        return KERR_RANGE;
    }
    return KERR_OK;
}

/* The CRTC and what hangs on it: on needs a mode and the connector, a plane
 * needs both its framebuffer and its CRTC, and an enabled CRTC. */
static int32_t check_crtc(const struct kms_state *now) {
    if (now->crtc.active && !now->crtc.enable) {
        return KERR_INVAL;
    }
    if (now->crtc.enable && now->connector_crtc != KMS_ID_CRTC) {
        return KERR_INVAL;
    }
    if ((now->plane.fb == 0u) != (now->plane.crtc == 0u)) {
        return KERR_INVAL;
    }
    return now->plane.crtc != 0u && !now->crtc.enable ? KERR_INVAL : KERR_OK;
}

int32_t kms_atomic_check(const struct kms_state *old, const struct kms_state *now, uint32_t flags,
                         const struct display_timing *current, const struct kms_atomic_ports *p) {
    int32_t rc;
    if (kms_atomic_is_modeset(old, now) && (flags & KMS_ATOMIC_ALLOW_MODESET) == 0u) {
        return KERR_INVAL;
    }
    rc = check_crtc(now);
    rc = rc != KERR_OK ? rc : check_plane(&now->plane, current, p);
    if (rc == KERR_OK && (flags & KMS_ATOMIC_PAGE_FLIP_EVENT) != 0u && !now->crtc.active) {
        rc = KERR_INVAL; /* no vsync to send it at */
    }
    return rc;
}
