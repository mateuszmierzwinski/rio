/* kms — the display card's objects and properties, and how each request
 * about them is answered (plan E2.7, docs/gpu/display-plan.md §4).
 *
 * Pure, so it is host-tested. One primary plane, one CRTC, one encoder (TMDS)
 * and one HDMI connector; the console's picture (/dev/fb0) is a framebuffer
 * object, shown on the plane while the display is lit, as Linux's fbdev
 * emulation does. Requests are answered as Linux 7.3.9 answers them through
 * vkms (refs/minikern/2026-12-21-kms-vkms.txt): the counts always given back,
 * a list copied only when the caller's room is enough for all of it, the
 * primary plane shown only to a client that asked for universal planes, the
 * atomic properties only to an atomic client, ENOENT for an id that is not
 * an object of the kind asked. Structures are drm_mode.h's (MIT) layouts.
 * Nothing here is taken from Linux's DRM core (GPL).
 */
#ifndef MINIKERN_CORE_KMS_H
#define MINIKERN_CORE_KMS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/display_mode.h"

#define KMS_MAX_MODES 4u
#define KMS_EDID_BYTES 128u

/* drm_mode_modeinfo. */
struct kms_modeinfo {
    uint32_t clock;
    uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
    uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
    uint32_t vrefresh, flags, type;
    char name[32];
};

/* What the display is now: the kernel's snapshot, taken for each request. */
struct kms_card {
    bool connected;
    bool enabled;                /* the CRTC has a mode set */
    bool lit;                    /* the CRTC is active */
    uint32_t plane_fb;           /* the framebuffer on the plane, 0: none (the console's is KMS_ID_CONSOLE_FB) */
    uint32_t nmodes;             /* the preferred first */
    struct display_timing modes[KMS_MAX_MODES];
    struct display_timing current; /* when lit */
    uint32_t fb_width, fb_height, fb_pitch; /* plane_fb's */
    bool has_edid;
    uint8_t edid[KMS_EDID_BYTES];
};

/* One open's settings (SET_CLIENT_CAP). */
struct kms_client {
    bool stereo;
    bool universal;
    bool atomic;
    bool aspect;
    bool writeback;
};

/* Copies out to the program: 0, or KERR_FAULT. The kernel's uspace copy; a
 * test's memcpy. */
struct kms_io {
    int32_t (*copy_out)(uint64_t to, const void *from, uint32_t bytes);
};

/* drm_mode_modeinfo from a timing: name "WxH", 60 Hz, sync polarities, the
 * preferred and driver type bits; the picture's aspect only for a client that
 * asked (ASPECT_RATIO). */
void kms_modeinfo_from(const struct display_timing *t, bool preferred, bool aspect, struct kms_modeinfo *out);

/* The requests. `data` is the program's structure, copied in already; the
 * kernel copies it back. Each returns 0 or a KERR_. */
int32_t kms_get_cap(void *data);
int32_t kms_set_client_cap(struct kms_client *cl, const void *data);
/* `fbs`: the caller's own framebuffers' ids, as Linux lists them. */
int32_t kms_get_resources(const struct kms_card *card, const uint32_t *fbs, uint32_t nfbs, void *data,
                          const struct kms_io *io);
int32_t kms_get_crtc(const struct kms_card *card, const struct kms_client *cl, void *data);
int32_t kms_get_encoder(const struct kms_card *card, void *data);
int32_t kms_get_connector(const struct kms_card *card, const struct kms_client *cl, void *data,
                          const struct kms_io *io);
int32_t kms_get_property(void *data, const struct kms_io *io);
int32_t kms_get_blob(const struct kms_card *card, void *data, const struct kms_io *io);
int32_t kms_get_plane_resources(const struct kms_client *cl, void *data, const struct kms_io *io);
int32_t kms_get_plane(const struct kms_card *card, void *data, const struct kms_io *io);
int32_t kms_obj_get_properties(const struct kms_card *card, const struct kms_client *cl, void *data,
                               const struct kms_io *io);

/* Every property; its id is its value + 1. The order of each object's list
 * is Linux's. */
enum kms_prop {
    KMS_P_ACTIVE, KMS_P_MODE_ID, KMS_P_OUT_FENCE_PTR, KMS_P_VRR_ENABLED,
    KMS_P_EDID, KMS_P_DPMS, KMS_P_LINK_STATUS, KMS_P_NON_DESKTOP, KMS_P_TILE, KMS_P_CRTC_ID,
    KMS_P_TYPE, KMS_P_FB_ID, KMS_P_IN_FENCE_FD, KMS_P_CRTC_X, KMS_P_CRTC_Y, KMS_P_CRTC_W, KMS_P_CRTC_H,
    KMS_P_SRC_X, KMS_P_SRC_Y, KMS_P_SRC_W, KMS_P_SRC_H, KMS_P_IN_FORMATS, KMS_P_COUNT
};

/* Whether object `obj` (an id of KMS_ID_*) has property `prop` (an id). */
bool kms_object_has_property(uint32_t obj, uint32_t prop);

/* Property `prop`'s (an id) range, when it is a range or signed range:
 * true, the bounds, and whether they are signed; false for any other kind.
 * An unsigned range's bounds are the uint64_t ones (OUT_FENCE_PTR's -1 is
 * 2^64 - 1). */
bool kms_property_range(uint32_t prop, int64_t *min, int64_t *max, bool *is_signed);

/* The object ids, for the kernel and tests. */
enum {
    KMS_ID_PLANE = 32,
    KMS_ID_CRTC = 33,
    KMS_ID_ENCODER = 34,
    KMS_ID_CONNECTOR = 35,
    KMS_ID_CONSOLE_FB = 36,
    KMS_ID_BLOB_MODE = 37,
    KMS_ID_BLOB_FORMATS = 38,
    KMS_ID_BLOB_EDID = 39,
};

#endif
