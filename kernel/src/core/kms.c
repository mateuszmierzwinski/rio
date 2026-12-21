#include "core/kms.h"

#include <stddef.h>

#include "core/errno.h"

/* ── the request structures (drm_mode.h's layouts) ─────────────────────── */

struct card_res {
    uint64_t fb_id_ptr, crtc_id_ptr, connector_id_ptr, encoder_id_ptr;
    uint32_t count_fbs, count_crtcs, count_connectors, count_encoders;
    uint32_t min_width, max_width, min_height, max_height;
};
struct get_crtc {
    uint64_t set_connectors_ptr;
    uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
    struct kms_modeinfo mode;
};
struct get_encoder {
    uint32_t encoder_id, encoder_type, crtc_id, possible_crtcs, possible_clones;
};
struct get_connector {
    uint64_t encoders_ptr, modes_ptr, props_ptr, prop_values_ptr;
    uint32_t count_modes, count_props, count_encoders;
    uint32_t encoder_id, connector_id, connector_type, connector_type_id;
    uint32_t connection, mm_width, mm_height, subpixel, pad;
};
struct get_property {
    uint64_t values_ptr, enum_blob_ptr;
    uint32_t prop_id, flags;
    char name[32];
    uint32_t count_values, count_enum_blobs;
};
struct property_enum {
    uint64_t value;
    char name[32];
};
struct get_blob {
    uint32_t blob_id, length;
    uint64_t data;
};
struct plane_res {
    uint64_t plane_id_ptr;
    uint32_t count_planes, pad;
};
struct get_plane {
    uint32_t plane_id, crtc_id, fb_id, possible_crtcs, gamma_size, count_format_types;
    uint64_t format_type_ptr;
};
struct obj_props {
    uint64_t props_ptr, prop_values_ptr;
    uint32_t count_props, obj_id, obj_type, pad;
};
struct cap {
    uint64_t capability, value;
};

_Static_assert(sizeof(struct kms_modeinfo) == 68, "drm_mode_modeinfo");
_Static_assert(sizeof(struct card_res) == 64, "drm_mode_card_res");
_Static_assert(sizeof(struct get_crtc) == 104, "drm_mode_crtc");
_Static_assert(sizeof(struct get_connector) == 80, "drm_mode_get_connector");
_Static_assert(sizeof(struct get_property) == 64, "drm_mode_get_property");
_Static_assert(sizeof(struct property_enum) == 40, "drm_mode_property_enum");
_Static_assert(sizeof(struct obj_props) == 32, "drm_mode_obj_get_properties");

#define OBJ_CRTC 0xccccccccu
#define OBJ_CONNECTOR 0xc0c0c0c0u
#define OBJ_ENCODER 0xe0e0e0e0u
#define OBJ_PLANE 0xeeeeeeeeu
#define OBJ_FB 0xfbfbfbfbu

#define PROP_RANGE 2u
#define PROP_IMMUTABLE 4u
#define PROP_ENUM 8u
#define PROP_BLOB 16u
#define PROP_OBJECT (1u << 6)
#define PROP_SIGNED_RANGE (2u << 6)
#define PROP_ATOMIC 0x80000000u

#define TYPE_PREFERRED (1u << 3)
#define TYPE_DRIVER (1u << 6)
#define FLAG_PHSYNC 1u
#define FLAG_NHSYNC 2u
#define FLAG_PVSYNC 4u
#define FLAG_NVSYNC 8u
#define FLAG_PIC_AR_16_9 (2u << 19)

#define ENCODER_TMDS 2u
#define CONNECTOR_HDMIA 11u
#define CONNECTED 1u
#define DISCONNECTED 2u

#define FOURCC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
static const uint32_t plane_formats[] = {FOURCC('X', 'R', '2', '4'), FOURCC('A', 'R', '2', '4')};
#define FORMAT_COUNT 2u

/* A framebuffer's size: up to the largest mode the transmitter has
 * settings for (display_mode_cea); core/kmsfb.c checks the same. */
#define MIN_WIDTH 1u
#define MAX_WIDTH 1920u
#define MIN_HEIGHT 1u
#define MAX_HEIGHT 1080u

/* ── properties ────────────────────────────────────────────────────────── */

struct named_value {
    uint64_t value;
    const char *name;
};

struct property {
    const char *name;
    uint32_t flags;
    int64_t min, max;                /* a range's */
    uint32_t object_type;            /* an object's */
    const struct named_value *enums; /* an enum's */
    uint32_t nenums;
};

static const struct named_value dpms_names[] = {{0, "On"}, {1, "Standby"}, {2, "Suspend"}, {3, "Off"}};
static const struct named_value link_names[] = {{0, "Good"}, {1, "Bad"}};
static const struct named_value plane_type_names[] = {{0, "Overlay"}, {1, "Primary"}, {2, "Cursor"}};


#define INT32_LOW (-2147483647LL - 1)
#define INT32_HIGH 2147483647LL
#define UINT32_HIGH 4294967295LL

static const struct property properties[KMS_P_COUNT] = {
    [KMS_P_ACTIVE] = {"ACTIVE", PROP_RANGE | PROP_ATOMIC, 0, 1, 0, NULL, 0},
    [KMS_P_MODE_ID] = {"MODE_ID", PROP_BLOB | PROP_ATOMIC, 0, 0, 0, NULL, 0},
    [KMS_P_OUT_FENCE_PTR] = {"OUT_FENCE_PTR", PROP_RANGE | PROP_ATOMIC, 0, -1, 0, NULL, 0},
    [KMS_P_VRR_ENABLED] = {"VRR_ENABLED", PROP_RANGE, 0, 1, 0, NULL, 0},
    [KMS_P_EDID] = {"EDID", PROP_BLOB | PROP_IMMUTABLE, 0, 0, 0, NULL, 0},
    [KMS_P_DPMS] = {"DPMS", PROP_ENUM, 0, 0, 0, dpms_names, 4},
    [KMS_P_LINK_STATUS] = {"link-status", PROP_ENUM, 0, 0, 0, link_names, 2},
    [KMS_P_NON_DESKTOP] = {"non-desktop", PROP_RANGE | PROP_IMMUTABLE, 0, 1, 0, NULL, 0},
    [KMS_P_TILE] = {"TILE", PROP_BLOB | PROP_IMMUTABLE, 0, 0, 0, NULL, 0},
    [KMS_P_CRTC_ID] = {"CRTC_ID", PROP_OBJECT | PROP_ATOMIC, 0, 0, OBJ_CRTC, NULL, 0},
    [KMS_P_TYPE] = {"type", PROP_ENUM | PROP_IMMUTABLE, 0, 0, 0, plane_type_names, 3},
    [KMS_P_FB_ID] = {"FB_ID", PROP_OBJECT | PROP_ATOMIC, 0, 0, OBJ_FB, NULL, 0},
    [KMS_P_IN_FENCE_FD] = {"IN_FENCE_FD", PROP_SIGNED_RANGE | PROP_ATOMIC, -1, INT32_HIGH, 0, NULL, 0},
    [KMS_P_CRTC_X] = {"CRTC_X", PROP_SIGNED_RANGE | PROP_ATOMIC, INT32_LOW, INT32_HIGH, 0, NULL, 0},
    [KMS_P_CRTC_Y] = {"CRTC_Y", PROP_SIGNED_RANGE | PROP_ATOMIC, INT32_LOW, INT32_HIGH, 0, NULL, 0},
    [KMS_P_CRTC_W] = {"CRTC_W", PROP_RANGE | PROP_ATOMIC, 0, INT32_HIGH, 0, NULL, 0},
    [KMS_P_CRTC_H] = {"CRTC_H", PROP_RANGE | PROP_ATOMIC, 0, INT32_HIGH, 0, NULL, 0},
    [KMS_P_SRC_X] = {"SRC_X", PROP_RANGE | PROP_ATOMIC, 0, UINT32_HIGH, 0, NULL, 0},
    [KMS_P_SRC_Y] = {"SRC_Y", PROP_RANGE | PROP_ATOMIC, 0, UINT32_HIGH, 0, NULL, 0},
    [KMS_P_SRC_W] = {"SRC_W", PROP_RANGE | PROP_ATOMIC, 0, UINT32_HIGH, 0, NULL, 0},
    [KMS_P_SRC_H] = {"SRC_H", PROP_RANGE | PROP_ATOMIC, 0, UINT32_HIGH, 0, NULL, 0},
    [KMS_P_IN_FORMATS] = {"IN_FORMATS", PROP_BLOB | PROP_IMMUTABLE, 0, 0, 0, NULL, 0},
};

static const uint8_t crtc_props[] = {KMS_P_ACTIVE, KMS_P_MODE_ID, KMS_P_OUT_FENCE_PTR, KMS_P_VRR_ENABLED};
static const uint8_t connector_props[] = {KMS_P_EDID, KMS_P_DPMS, KMS_P_LINK_STATUS, KMS_P_NON_DESKTOP, KMS_P_TILE, KMS_P_CRTC_ID};
static const uint8_t plane_props[] = {KMS_P_TYPE,   KMS_P_FB_ID,  KMS_P_IN_FENCE_FD, KMS_P_CRTC_ID, KMS_P_CRTC_X, KMS_P_CRTC_Y,
                                      KMS_P_CRTC_W, KMS_P_CRTC_H, KMS_P_SRC_X,       KMS_P_SRC_Y,   KMS_P_SRC_W,  KMS_P_SRC_H,
                                      KMS_P_IN_FORMATS};

/* An object's current value for property `p`. */
static uint64_t crtc_value(const struct kms_card *card, uint32_t p) {
    switch (p) {
    case KMS_P_ACTIVE:
        return card->lit ? 1u : 0u;
    case KMS_P_MODE_ID:
        return card->enabled ? KMS_ID_BLOB_MODE : 0u;
    default:
        return 0; /* OUT_FENCE_PTR, VRR_ENABLED */
    }
}

static uint64_t connector_value(const struct kms_card *card, uint32_t p) {
    switch (p) {
    case KMS_P_EDID:
        return card->connected && card->has_edid ? KMS_ID_BLOB_EDID : 0u;
    case KMS_P_DPMS:
        return card->lit ? 0u : 3u; /* On, or Off */
    case KMS_P_CRTC_ID:
        return card->enabled ? KMS_ID_CRTC : 0u;
    default:
        return 0; /* link-status Good, non-desktop, TILE */
    }
}

/* The plane's position and size: the picture on the whole mode while lit. */
static uint64_t plane_geometry(const struct kms_card *card, uint32_t p) {
    switch (p) {
    case KMS_P_CRTC_W:
        return card->current.hactive;
    case KMS_P_CRTC_H:
        return card->current.vactive;
    case KMS_P_SRC_W:
        return (uint64_t)card->fb_width << 16;
    case KMS_P_SRC_H:
        return (uint64_t)card->fb_height << 16;
    default:
        return 0; /* CRTC_X, CRTC_Y, SRC_X, SRC_Y */
    }
}

static uint64_t plane_value(const struct kms_card *card, uint32_t p) {
    switch (p) {
    case KMS_P_TYPE:
        return 1; /* Primary */
    case KMS_P_FB_ID:
        return card->plane_fb;
    case KMS_P_IN_FENCE_FD:
        return (uint64_t)-1;
    case KMS_P_CRTC_ID:
        return card->plane_fb != 0u ? KMS_ID_CRTC : 0u;
    case KMS_P_IN_FORMATS:
        return KMS_ID_BLOB_FORMATS;
    default:
        return card->plane_fb != 0u ? plane_geometry(card, p) : 0u;
    }
}

/* ── giving lists back ─────────────────────────────────────────────────── */

/* Element by element while the caller's room lasts (resources, planes,
 * object properties): Linux copies what fits and reports the whole count. */
static int32_t give_each(const struct kms_io *io, uint64_t to, uint32_t room, uint32_t i, const void *item,
                         uint32_t size) {
    return i < room ? io->copy_out(to + (uint64_t)i * size, item, size) : KERR_OK;
}

/* All of a list or none of it (modes, encoders, formats): only a room that
 * holds every item is written to. */
static int32_t give_all(const struct kms_io *io, uint64_t to, uint32_t room, const void *items, uint32_t n,
                        uint32_t size) {
    return n != 0u && room >= n ? io->copy_out(to, items, n * size) : KERR_OK;
}

/* ── modes ─────────────────────────────────────────────────────────────── */

static void name_of_mode(uint16_t w, uint16_t h, char out[32]) {
    char digits[12];
    uint32_t at = 0, n;
    uint32_t parts[2] = {w, h};
    for (uint32_t p = 0; p < 2u; p++) {
        n = 0;
        for (uint32_t v = parts[p]; v != 0u || n == 0u; v /= 10u) {
            digits[n++] = (char)('0' + v % 10u);
        }
        while (n > 0u) {
            out[at++] = digits[--n];
        }
        out[at++] = p == 0u ? 'x' : '\0';
    }
    while (at < 32u) {
        out[at++] = '\0';
    }
}

void kms_modeinfo_from(const struct display_timing *t, bool preferred, bool aspect, struct kms_modeinfo *out) {
    uint64_t frame = (uint64_t)t->htotal * t->vtotal;
    *out = (struct kms_modeinfo){0};
    out->clock = t->pixel_khz;
    out->hdisplay = t->hactive;
    out->hsync_start = t->hsync_start;
    out->hsync_end = t->hsync_end;
    out->htotal = t->htotal;
    out->vdisplay = t->vactive;
    out->vsync_start = t->vsync_start;
    out->vsync_end = t->vsync_end;
    out->vtotal = t->vtotal;
    out->vrefresh = frame != 0u ? (uint32_t)(((uint64_t)t->pixel_khz * 1000u + frame / 2u) / frame) : 0u;
    out->flags = (t->hsync_positive ? FLAG_PHSYNC : FLAG_NHSYNC) | (t->vsync_positive ? FLAG_PVSYNC : FLAG_NVSYNC);
    out->flags |= aspect && t->vic != 0u ? FLAG_PIC_AR_16_9 : 0u;
    out->type = TYPE_DRIVER | (preferred ? TYPE_PREFERRED : 0u);
    name_of_mode(t->hactive, t->vactive, out->name);
}

/* ── capabilities ──────────────────────────────────────────────────────── */

#define CAP_DUMB_BUFFER 0x1u
#define CAP_ATOMIC_ASYNC_PAGE_FLIP 0x15u

static const uint64_t cap_values[CAP_ATOMIC_ASYNC_PAGE_FLIP + 1u] = {
    [0x1] = 1,  /* DUMB_BUFFER (E2.8) */
    [0x2] = 1,  /* VBLANK_HIGH_CRTC */
    [0x3] = 24, /* DUMB_PREFERRED_DEPTH */
    [0x5] = 3,  /* PRIME: import and export */
    [0x6] = 1,  /* TIMESTAMP_MONOTONIC */
    [0x8] = 64, /* CURSOR_WIDTH: the default with no cursor plane */
    [0x9] = 64, /* CURSOR_HEIGHT */
    [0x10] = 1, /* ADDFB2_MODIFIERS */
    [0x12] = 1, /* CRTC_IN_VBLANK_EVENT */
};

int32_t kms_get_cap(void *data) {
    struct cap *c = data;
    if (c->capability < CAP_DUMB_BUFFER || c->capability > CAP_ATOMIC_ASYNC_PAGE_FLIP ||
        (c->capability > 0x9u && c->capability < 0x10u)) {
        c->value = 0;
        return KERR_INVAL;
    }
    c->value = cap_values[c->capability];
    return KERR_OK;
}

#define CLIENT_STEREO_3D 1u
#define CLIENT_UNIVERSAL_PLANES 2u
#define CLIENT_ATOMIC 3u
#define CLIENT_ASPECT_RATIO 4u
#define CLIENT_WRITEBACK_CONNECTORS 5u
#define CLIENT_CURSOR_PLANE_HOTSPOT 6u

/* A yes-or-no setting: 0 or 1, anything else EINVAL. */
static int32_t set_flag(bool *flag, uint64_t value) {
    if (value > 1u) {
        return KERR_INVAL;
    }
    *flag = value != 0u;
    return KERR_OK;
}

int32_t kms_set_client_cap(struct kms_client *cl, const void *data) {
    const struct cap *c = data;
    switch (c->capability) {
    case CLIENT_STEREO_3D:
        return set_flag(&cl->stereo, c->value);
    case CLIENT_UNIVERSAL_PLANES:
        return set_flag(&cl->universal, c->value);
    case CLIENT_ATOMIC:
        if (c->value > 2u) {
            return KERR_INVAL;
        }
        cl->atomic = c->value != 0u;
        cl->universal = cl->universal || cl->atomic;
        return KERR_OK;
    case CLIENT_ASPECT_RATIO:
        return set_flag(&cl->aspect, c->value);
    case CLIENT_WRITEBACK_CONNECTORS:
        return cl->atomic ? set_flag(&cl->writeback, c->value) : KERR_INVAL;
    case CLIENT_CURSOR_PLANE_HOTSPOT:
        return KERR_NOTSUP;
    default:
        return KERR_INVAL;
    }
}

/* ── resources and objects ─────────────────────────────────────────────── */

int32_t kms_get_resources(const struct kms_card *card, const uint32_t *fbs, uint32_t nfbs, void *data,
                          const struct kms_io *io) {
    struct card_res *r = data;
    static const uint32_t crtc = KMS_ID_CRTC, encoder = KMS_ID_ENCODER, connector = KMS_ID_CONNECTOR;
    int32_t rc = KERR_OK;
    for (uint32_t i = 0; i < nfbs && rc == KERR_OK; i++) {
        rc = give_each(io, r->fb_id_ptr, r->count_fbs, i, &fbs[i], 4);
    }
    rc = rc != KERR_OK ? rc : give_each(io, r->crtc_id_ptr, r->count_crtcs, 0, &crtc, 4);
    rc = rc != KERR_OK ? rc : give_each(io, r->encoder_id_ptr, r->count_encoders, 0, &encoder, 4);
    rc = rc != KERR_OK ? rc : give_each(io, r->connector_id_ptr, r->count_connectors, 0, &connector, 4);
    (void)card;
    if (rc != KERR_OK) {
        return rc;
    }
    r->count_fbs = nfbs; /* the caller's own framebuffers */
    r->count_crtcs = 1;
    r->count_encoders = 1;
    r->count_connectors = 1;
    r->min_width = MIN_WIDTH;
    r->max_width = MAX_WIDTH;
    r->min_height = MIN_HEIGHT;
    r->max_height = MAX_HEIGHT;
    return KERR_OK;
}

int32_t kms_get_crtc(const struct kms_card *card, const struct kms_client *cl, void *data) {
    struct get_crtc *c = data;
    if (c->crtc_id != KMS_ID_CRTC) {
        return KERR_NOENT;
    }
    c->gamma_size = 0;
    c->fb_id = card->plane_fb;
    c->x = 0;
    c->y = 0;
    c->mode_valid = card->enabled ? 1u : 0u;
    c->mode = (struct kms_modeinfo){0};
    if (card->enabled) {
        kms_modeinfo_from(&card->current, false, cl->aspect, &c->mode);
    }
    return KERR_OK;
}

int32_t kms_get_encoder(const struct kms_card *card, void *data) {
    struct get_encoder *e = data;
    if (e->encoder_id != KMS_ID_ENCODER) {
        return KERR_NOENT;
    }
    e->encoder_type = ENCODER_TMDS;
    e->crtc_id = card->enabled ? KMS_ID_CRTC : 0u;
    e->possible_crtcs = 1;
    e->possible_clones = 1;
    return KERR_OK;
}

/* ── properties of objects ─────────────────────────────────────────────── */

/* The list an object of `type` has, or NULL for no such object (n 0). */
static const uint8_t *list_of(uint32_t id, uint32_t type, uint32_t *n) {
    if (id == KMS_ID_CRTC && type == OBJ_CRTC) {
        *n = sizeof crtc_props;
        return crtc_props;
    }
    if (id == KMS_ID_CONNECTOR && type == OBJ_CONNECTOR) {
        *n = sizeof connector_props;
        return connector_props;
    }
    if (id == KMS_ID_PLANE && type == OBJ_PLANE) {
        *n = sizeof plane_props;
        return plane_props;
    }
    *n = 0;
    return NULL;
}

static uint64_t value_of(const struct kms_card *card, uint32_t type, uint32_t p) {
    return type == OBJ_CRTC ? crtc_value(card, p) : type == OBJ_CONNECTOR ? connector_value(card, p)
                                                                         : plane_value(card, p);
}

/* An object's properties as one client sees them: the atomic ones only for
 * an atomic client. Copied element by element; `*count` the whole number. */
static int32_t give_properties(const struct kms_card *card, const struct kms_client *cl, uint32_t type,
                               uint64_t ids_to, uint64_t values_to, uint32_t *count, const struct kms_io *io) {
    uint32_t n = 0, shown = 0;
    const uint8_t *list = list_of(type == OBJ_CRTC ? KMS_ID_CRTC : type == OBJ_CONNECTOR ? KMS_ID_CONNECTOR
                                                                                           : KMS_ID_PLANE,
                                  type, &n);
    int32_t rc = KERR_OK;
    for (uint32_t i = 0; i < n && rc == KERR_OK; i++) {
        uint32_t id = list[i] + 1u;
        uint64_t value = value_of(card, type, list[i]);
        if ((properties[list[i]].flags & PROP_ATOMIC) != 0u && !cl->atomic) {
            continue;
        }
        rc = give_each(io, ids_to, *count, shown, &id, 4);
        rc = rc != KERR_OK ? rc : give_each(io, values_to, *count, shown, &value, 8);
        shown++;
    }
    *count = shown;
    return rc;
}

int32_t kms_obj_get_properties(const struct kms_card *card, const struct kms_client *cl, void *data,
                               const struct kms_io *io) {
    struct obj_props *q = data;
    uint32_t n = 0;
    if (list_of(q->obj_id, q->obj_type, &n) == NULL) {
        return q->obj_id == KMS_ID_ENCODER && q->obj_type == OBJ_ENCODER ? KERR_INVAL : KERR_NOENT;
    }
    return give_properties(card, cl, q->obj_type, q->props_ptr, q->prop_values_ptr, &q->count_props, io);
}

/* ── connector ─────────────────────────────────────────────────────────── */

/* The connector's modes, all or none, as the client may see them. */
static int32_t give_modes(const struct kms_card *card, const struct kms_client *cl, struct get_connector *k,
                          const struct kms_io *io) {
    struct kms_modeinfo modes[KMS_MAX_MODES];
    uint32_t n = card->connected ? card->nmodes : 0u;
    for (uint32_t i = 0; i < n; i++) {
        kms_modeinfo_from(&card->modes[i], i == 0u, cl->aspect, &modes[i]);
    }
    int32_t rc = give_all(io, k->modes_ptr, k->count_modes, modes, n, sizeof modes[0]);
    k->count_modes = n;
    return rc;
}

/* The monitor's size, from its EDID's centimetres; 0 without one. */
static void monitor_size(const struct kms_card *card, struct get_connector *k) {
    bool known = card->connected && card->has_edid;
    k->mm_width = known ? card->edid[21] * 10u : 0u;
    k->mm_height = known ? card->edid[22] * 10u : 0u;
}

int32_t kms_get_connector(const struct kms_card *card, const struct kms_client *cl, void *data,
                          const struct kms_io *io) {
    struct get_connector *k = data;
    static const uint32_t encoder = KMS_ID_ENCODER;
    int32_t rc;
    if (k->connector_id != KMS_ID_CONNECTOR) {
        return KERR_NOENT;
    }
    rc = give_modes(card, cl, k, io);
    rc = rc != KERR_OK ? rc : give_all(io, k->encoders_ptr, k->count_encoders, &encoder, 1, 4);
    k->count_encoders = 1;
    rc = rc != KERR_OK ? rc
                       : give_properties(card, cl, OBJ_CONNECTOR, k->props_ptr, k->prop_values_ptr,
                                         &k->count_props, io);
    k->encoder_id = card->enabled ? KMS_ID_ENCODER : 0u;
    k->connector_type = CONNECTOR_HDMIA;
    k->connector_type_id = 1;
    k->connection = card->connected ? CONNECTED : DISCONNECTED;
    k->subpixel = 0;
    monitor_size(card, k);
    return rc;
}

/* ── one property ──────────────────────────────────────────────────────── */

/* Its values (a range's bounds, an object's type, an enum's values), each
 * while the room lasts; the enum entries the same way. */
static int32_t give_property_values(const struct property *p, struct get_property *g, const struct kms_io *io) {
    uint64_t range[2] = {(uint64_t)p->min, (uint64_t)p->max}, object = p->object_type;
    uint32_t nvalues = (p->flags & PROP_ENUM) != 0u ? p->nenums : (p->flags & PROP_BLOB) != 0u ? 0u
                                                               : (p->flags & PROP_OBJECT) == PROP_OBJECT ? 1u : 2u;
    int32_t rc = KERR_OK;
    for (uint32_t i = 0; i < nvalues && rc == KERR_OK; i++) {
        uint64_t v = p->nenums != 0u ? p->enums[i].value : (p->flags & PROP_OBJECT) == PROP_OBJECT ? object : range[i];
        rc = give_each(io, g->values_ptr, g->count_values, i, &v, 8);
    }
    for (uint32_t i = 0; i < p->nenums && rc == KERR_OK; i++) {
        struct property_enum e = {p->enums[i].value, {0}};
        for (uint32_t c = 0; p->enums[i].name[c] != '\0' && c < 31u; c++) {
            e.name[c] = p->enums[i].name[c];
        }
        rc = give_each(io, g->enum_blob_ptr, g->count_enum_blobs, i, &e, sizeof e);
    }
    g->count_values = nvalues;
    g->count_enum_blobs = p->nenums;
    return rc;
}

int32_t kms_get_property(void *data, const struct kms_io *io) {
    struct get_property *g = data;
    const struct property *p;
    uint32_t c = 0;
    if (g->prop_id == 0u || g->prop_id > KMS_P_COUNT) {
        return KERR_NOENT;
    }
    p = &properties[g->prop_id - 1u];
    for (; c < 31u && p->name[c] != '\0'; c++) {
        g->name[c] = p->name[c];
    }
    for (; c < 32u; c++) {
        g->name[c] = '\0';
    }
    g->flags = p->flags;
    return give_property_values(p, g, io);
}

/* ── blobs ─────────────────────────────────────────────────────────────── */

/* The IN_FORMATS blob: a drm_format_modifier_blob header, the formats, and
 * one modifier (linear) for all of them. */
#define BLOB_HEADER_BYTES 24u /* drm_format_modifier_blob */
#define MODIFIER_BYTES 24u    /* drm_format_modifier */
#define FORMATS_BLOB_BYTES (BLOB_HEADER_BYTES + 4u * FORMAT_COUNT + MODIFIER_BYTES)

static void formats_blob(uint8_t out[FORMATS_BLOB_BYTES]) {
    const uint32_t header[6] = {1, 0, FORMAT_COUNT, BLOB_HEADER_BYTES, 1, BLOB_HEADER_BYTES + 4u * FORMAT_COUNT};
    const uint64_t modifier[3] = {(1u << FORMAT_COUNT) - 1u, 0, 0}; /* formats mask; offset 0, pad; LINEAR */
    for (uint32_t i = 0; i < BLOB_HEADER_BYTES; i++) {
        out[i] = (uint8_t)(header[i / 4u] >> (8u * (i % 4u)));
    }
    for (uint32_t i = 0; i < 4u * FORMAT_COUNT; i++) {
        out[BLOB_HEADER_BYTES + i] = (uint8_t)(plane_formats[i / 4u] >> (8u * (i % 4u)));
    }
    for (uint32_t i = 0; i < MODIFIER_BYTES; i++) {
        out[BLOB_HEADER_BYTES + 4u * FORMAT_COUNT + i] = (uint8_t)(modifier[i / 8u] >> (8u * (i % 8u)));
    }
}

/* A blob's bytes into `buf` (room for the largest), its length; 0 for an id
 * that is no blob now. */
static uint32_t blob_bytes(const struct kms_card *card, uint32_t id, uint8_t *buf) {
    struct kms_modeinfo m;
    if (id == KMS_ID_BLOB_MODE && card->enabled) {
        kms_modeinfo_from(&card->current, false, false, &m);
        for (uint32_t i = 0; i < sizeof m; i++) {
            buf[i] = ((const uint8_t *)&m)[i];
        }
        return sizeof m;
    }
    if (id == KMS_ID_BLOB_FORMATS) {
        formats_blob(buf);
        return FORMATS_BLOB_BYTES;
    }
    if (id == KMS_ID_BLOB_EDID && card->connected && card->has_edid) {
        for (uint32_t i = 0; i < KMS_EDID_BYTES; i++) {
            buf[i] = card->edid[i];
        }
        return KMS_EDID_BYTES;
    }
    return 0;
}

/* Copied only when the caller's length is the blob's exactly, as Linux does;
 * the length always given back. */
int32_t kms_get_blob(const struct kms_card *card, void *data, const struct kms_io *io) {
    struct get_blob *b = data;
    uint8_t buf[KMS_EDID_BYTES];
    uint32_t n = blob_bytes(card, b->blob_id, buf);
    int32_t rc = KERR_OK;
    if (n == 0u) {
        return KERR_NOENT;
    }
    if (b->length == n) {
        rc = io->copy_out(b->data, buf, n);
    }
    b->length = n;
    return rc;
}

/* ── planes ────────────────────────────────────────────────────────────── */

int32_t kms_get_plane_resources(const struct kms_client *cl, void *data, const struct kms_io *io) {
    struct plane_res *r = data;
    static const uint32_t plane = KMS_ID_PLANE;
    uint32_t n = cl->universal ? 1u : 0u; /* the primary plane is shown only to who asked */
    int32_t rc = n != 0u ? give_each(io, r->plane_id_ptr, r->count_planes, 0, &plane, 4) : KERR_OK;
    r->count_planes = n;
    return rc;
}

int32_t kms_get_plane(const struct kms_card *card, void *data, const struct kms_io *io) {
    struct get_plane *p = data;
    int32_t rc;
    if (p->plane_id != KMS_ID_PLANE) {
        return KERR_NOENT;
    }
    p->crtc_id = card->plane_fb != 0u ? KMS_ID_CRTC : 0u;
    p->fb_id = card->plane_fb;
    p->possible_crtcs = 1;
    p->gamma_size = 0;
    rc = give_all(io, p->format_type_ptr, p->count_format_types, plane_formats, FORMAT_COUNT, 4);
    p->count_format_types = FORMAT_COUNT;
    return rc;
}

bool kms_object_has_property(uint32_t obj, uint32_t prop) {
    uint32_t n = 0;
    const uint8_t *list = list_of(obj, obj == KMS_ID_CRTC ? OBJ_CRTC : obj == KMS_ID_CONNECTOR ? OBJ_CONNECTOR : OBJ_PLANE, &n);
    for (uint32_t i = 0; list != NULL && i < n; i++) {
        if (list[i] + 1u == prop) {
            return true;
        }
    }
    return false;
}

bool kms_property_range(uint32_t prop, int64_t *min, int64_t *max, bool *is_signed) {
    const struct property *p = prop == 0u || prop > KMS_P_COUNT ? NULL : &properties[prop - 1u];
    if (p == NULL || ((p->flags & PROP_RANGE) == 0u && (p->flags & PROP_SIGNED_RANGE) != PROP_SIGNED_RANGE)) {
        return false;
    }
    *min = p->min;
    *max = p->max;
    *is_signed = (p->flags & PROP_SIGNED_RANGE) == PROP_SIGNED_RANGE;
    return true;
}
