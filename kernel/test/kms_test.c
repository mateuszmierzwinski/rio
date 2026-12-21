/* The display card's objects, properties and requests (E2.7), answered as
 * Linux's vkms answers them (refs/minikern/2026-12-21-kms-vkms.txt). */
#include "core/kms.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define BAD_ADDRESS 8u

/* Copies to the test's memory; BAD_ADDRESS faults, as an unmapped page does. */
static int32_t fake_copy_out(uint64_t to, const void *from, uint32_t bytes) {
    if (to == BAD_ADDRESS) {
        return KERR_FAULT;
    }
    memcpy((void *)(uintptr_t)to, from, bytes);
    return KERR_OK;
}

static const struct kms_io io = {fake_copy_out};

static const struct display_timing p1080 = {148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, true, true, 16};
static const struct display_timing p720 = {74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, true, true, 4};

/* A lit display with a monitor and its EDID: the board today. */
static struct kms_card lit_card(void) {
    struct kms_card c = {.connected = true, .enabled = true, .lit = true, .plane_fb = KMS_ID_CONSOLE_FB,
                         .nmodes = 2, .fb_width = 1280, .fb_height = 720, .fb_pitch = 5120, .has_edid = true};
    c.modes[0] = p720;
    c.modes[1] = p1080;
    c.current = p720;
    c.edid[21] = 48; /* 48 x 27 cm */
    c.edid[22] = 27;
    return c;
}

/* drm_mode.h's structures, as the test needs them. */
struct card_res {
    uint64_t fb, crtc, connector, encoder;
    uint32_t nfb, ncrtc, nconnector, nencoder, min_w, max_w, min_h, max_h;
};
struct get_connector {
    uint64_t encoders, modes, props, values;
    uint32_t nmodes, nprops, nencoders, encoder_id, connector_id, type, type_id, connection, mm_w, mm_h, sub, pad;
};
struct get_property {
    uint64_t values, enums;
    uint32_t id, flags;
    char name[32];
    uint32_t nvalues, nenums;
};
struct obj_props {
    uint64_t props, values;
    uint32_t count, id, type, pad;
};
struct cap {
    uint64_t which, value;
};

#define OBJ_CRTC 0xccccccccu
#define OBJ_CONNECTOR 0xc0c0c0c0u
#define OBJ_ENCODER 0xe0e0e0e0u
#define OBJ_PLANE 0xeeeeeeeeu

static void test_a_mode_as_linux_writes_it(void) {
    struct kms_modeinfo m;
    kms_modeinfo_from(&p1080, true, false, &m);
    KTEST_CHECK(m.clock == 148500 && m.hdisplay == 1920 && m.vdisplay == 1080 && m.vrefresh == 60);
    KTEST_CHECK(m.flags == 0x5u && m.type == 0x48u && strcmp(m.name, "1920x1080") == 0);
    kms_modeinfo_from(&p720, false, true, &m);
    KTEST_CHECK(m.flags == (0x5u | 2u << 19) && m.type == 0x40u && strcmp(m.name, "1280x720") == 0);
}

static void test_caps_and_unknown_caps(void) {
    struct cap c = {0x6, 9};
    KTEST_CHECK(kms_get_cap(&c) == KERR_OK && c.value == 1u);
    c = (struct cap){0x1, 9};
    KTEST_CHECK(kms_get_cap(&c) == KERR_OK && c.value == 1u); /* dumb buffers (E2.8) */
    c = (struct cap){0x5, 9};
    KTEST_CHECK(kms_get_cap(&c) == KERR_OK && c.value == 3u); /* PRIME import and export */
    c = (struct cap){0xa, 9};
    KTEST_CHECK(kms_get_cap(&c) == KERR_INVAL);
    c = (struct cap){0x99, 9};
    KTEST_CHECK(kms_get_cap(&c) == KERR_INVAL);
}

/* As vkms answered: each 0/1 cap refuses 2, ATOMIC takes 2, writeback needs
 * atomic first, the cursor hotspot is not supported, others unknown. */
static void test_client_caps(void) {
    struct kms_client cl = {0};
    struct cap c = {1, 2};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_INVAL);
    c = (struct cap){5, 1};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_INVAL);
    c = (struct cap){3, 2};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_OK && cl.atomic && cl.universal);
    c = (struct cap){3, 3};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_INVAL);
    c = (struct cap){5, 1};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_OK);
    c = (struct cap){6, 1};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_NOTSUP);
    c = (struct cap){7, 1};
    KTEST_CHECK(kms_set_client_cap(&cl, &c) == KERR_INVAL);
}

static void test_resources_count_fill_and_fault(void) {
    struct kms_card card = lit_card();
    struct card_res r = {0};
    uint32_t crtcs[4] = {0};
    KTEST_CHECK(kms_get_resources(&card, NULL, 0, &r, &io) == KERR_OK);
    KTEST_CHECK(r.ncrtc == 1u && r.nencoder == 1u && r.nconnector == 1u && r.nfb == 0u);
    r = (struct card_res){.crtc = (uintptr_t)crtcs, .ncrtc = 3};
    KTEST_CHECK(kms_get_resources(&card, NULL, 0, &r, &io) == KERR_OK && crtcs[0] == KMS_ID_CRTC && r.ncrtc == 1u);
    r = (struct card_res){.crtc = BAD_ADDRESS, .ncrtc = 3};
    KTEST_CHECK(kms_get_resources(&card, NULL, 0, &r, &io) == KERR_FAULT);
}

/* The modes, all or none: too little room with a bad address copies nothing
 * and succeeds; room enough with a bad address faults. */
static void test_connector_modes_all_or_none(void) {
    struct kms_card card = lit_card();
    struct kms_client cl = {0};
    struct kms_modeinfo modes[4];
    struct get_connector k = {.connector_id = KMS_ID_CONNECTOR};
    KTEST_CHECK(kms_get_connector(&card, &cl, &k, &io) == KERR_OK);
    KTEST_CHECK(k.nmodes == 2u && k.nencoders == 1u && k.connection == 1u && k.type == 11u);
    KTEST_CHECK(k.mm_w == 480u && k.mm_h == 270u && k.encoder_id == KMS_ID_ENCODER && k.nprops == 5u);
    k = (struct get_connector){.connector_id = KMS_ID_CONNECTOR, .nmodes = 1, .modes = BAD_ADDRESS};
    KTEST_CHECK(kms_get_connector(&card, &cl, &k, &io) == KERR_OK && k.nmodes == 2u);
    k = (struct get_connector){.connector_id = KMS_ID_CONNECTOR, .nmodes = 4, .modes = BAD_ADDRESS};
    KTEST_CHECK(kms_get_connector(&card, &cl, &k, &io) == KERR_FAULT);
    k = (struct get_connector){.connector_id = KMS_ID_CONNECTOR, .nmodes = 4, .modes = (uintptr_t)modes};
    KTEST_CHECK(kms_get_connector(&card, &cl, &k, &io) == KERR_OK);
    KTEST_CHECK((modes[0].type & 0x8u) != 0u && modes[0].hdisplay == 1280u && (modes[1].type & 0x8u) == 0u);
    k = (struct get_connector){.connector_id = KMS_ID_ENCODER};
    KTEST_CHECK(kms_get_connector(&card, &cl, &k, &io) == KERR_NOENT);
}

static void test_no_monitor_no_modes(void) {
    struct kms_card card = lit_card();
    struct kms_client cl = {0};
    struct get_connector k = {.connector_id = KMS_ID_CONNECTOR};
    card.connected = false;
    card.lit = false;
    card.enabled = false;
    card.plane_fb = 0;
    KTEST_CHECK(kms_get_connector(&card, &cl, &k, &io) == KERR_OK);
    KTEST_CHECK(k.nmodes == 0u && k.connection == 2u && k.encoder_id == 0u && k.mm_w == 0u);
}

/* Reads one property's name and flags. */
static struct get_property property(uint32_t id) {
    struct get_property p = {.id = id};
    (void)kms_get_property(&p, &io);
    return p;
}

/* The ids an object shows a client, and how many. */
static uint32_t shown(uint32_t id, uint32_t type, bool atomic, uint32_t ids[32], int32_t *rc) {
    struct kms_card card = lit_card();
    struct kms_client cl = {.atomic = atomic, .universal = atomic};
    uint64_t values[32];
    struct obj_props q = {(uintptr_t)ids, (uintptr_t)values, 32, id, type, 0};
    *rc = kms_obj_get_properties(&card, &cl, &q, &io);
    return q.count;
}

static void test_atomic_properties_only_for_atomic_clients(void) {
    uint32_t ids[32];
    int32_t rc;
    KTEST_CHECK(shown(KMS_ID_CRTC, OBJ_CRTC, false, ids, &rc) == 1u && rc == KERR_OK);
    KTEST_CHECK(strcmp(property(ids[0]).name, "VRR_ENABLED") == 0);
    KTEST_CHECK(shown(KMS_ID_CRTC, OBJ_CRTC, true, ids, &rc) == 4u);
    KTEST_CHECK(strcmp(property(ids[0]).name, "ACTIVE") == 0 && strcmp(property(ids[1]).name, "MODE_ID") == 0);
    KTEST_CHECK(shown(KMS_ID_PLANE, OBJ_PLANE, false, ids, &rc) == 2u && strcmp(property(ids[0]).name, "type") == 0);
    KTEST_CHECK(strcmp(property(ids[1]).name, "IN_FORMATS") == 0); /* not atomic: vkms shows it too */
    KTEST_CHECK(shown(KMS_ID_PLANE, OBJ_PLANE, true, ids, &rc) == 13u);
    KTEST_CHECK(shown(KMS_ID_CONNECTOR, OBJ_CONNECTOR, true, ids, &rc) == 6u);
    KTEST_CHECK(strcmp(property(ids[0]).name, "EDID") == 0 && strcmp(property(ids[5]).name, "CRTC_ID") == 0);
}

static void test_the_wrong_object_is_refused(void) {
    uint32_t ids[32];
    int32_t rc;
    (void)shown(KMS_ID_CRTC, OBJ_ENCODER, true, ids, &rc);
    KTEST_CHECK(rc == KERR_NOENT);
    (void)shown(KMS_ID_ENCODER, OBJ_CRTC, true, ids, &rc);
    KTEST_CHECK(rc == KERR_NOENT);
    (void)shown(KMS_ID_ENCODER, OBJ_ENCODER, true, ids, &rc);
    KTEST_CHECK(rc == KERR_INVAL); /* an encoder has no properties */
    KTEST_CHECK(property(KMS_ID_CRTC).name[0] == '\0');
}

/* A range's two bounds, an enum's values and names, an object's type, a
 * blob nothing. */
static void test_property_values(void) {
    uint64_t values[8];
    struct { uint64_t value; char name[32]; } enums[8];
    struct get_property p;
    uint32_t ids[32];
    int32_t rc;
    (void)shown(KMS_ID_CONNECTOR, OBJ_CONNECTOR, true, ids, &rc);
    p = (struct get_property){(uintptr_t)values, (uintptr_t)enums, ids[1], 0, {0}, 8, 8};
    KTEST_CHECK(kms_get_property(&p, &io) == KERR_OK && strcmp(p.name, "DPMS") == 0);
    KTEST_CHECK(p.nvalues == 4u && p.nenums == 4u && values[3] == 3u && strcmp(enums[3].name, "Off") == 0);
    p = (struct get_property){(uintptr_t)values, (uintptr_t)enums, ids[5], 0, {0}, 8, 8};
    KTEST_CHECK(kms_get_property(&p, &io) == KERR_OK && p.nvalues == 1u && values[0] == OBJ_CRTC);
    p = (struct get_property){(uintptr_t)values, (uintptr_t)enums, ids[0], 0, {0}, 8, 8};
    KTEST_CHECK(kms_get_property(&p, &io) == KERR_OK && p.nvalues == 0u && p.nenums == 0u);
    p = (struct get_property){BAD_ADDRESS, 0, ids[3], 0, {0}, 1, 0}; /* one bound fits: written, faults */
    KTEST_CHECK(kms_get_property(&p, &io) == KERR_FAULT);
    p = (struct get_property){.id = 0};
    KTEST_CHECK(kms_get_property(&p, &io) == KERR_NOENT);
}

/* Copied only at exactly its length, the length always told. */
static void test_blobs(void) {
    struct kms_card card = lit_card();
    uint8_t buf[256];
    struct { uint32_t id, length; uint64_t data; } b = {KMS_ID_BLOB_MODE, 0, (uintptr_t)buf};
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_OK && b.length == 68u);
    b.length = 100;
    buf[0] = 0xee;
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_OK && b.length == 68u && buf[0] == 0xee);
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_OK && buf[0] == 0x0a && buf[1] == 0x22); /* 74250 kHz */
    b = (typeof(b)){KMS_ID_BLOB_FORMATS, 0, (uintptr_t)buf};
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_OK && b.length == 56u);
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_OK);
    {
        uint32_t w[6];
        uint64_t mod[3];
        memcpy(w, buf, sizeof w);
        memcpy(mod, buf + 32, sizeof mod);
        KTEST_CHECK(w[0] == 1u && w[2] == 2u && w[3] == 24u && w[4] == 1u && w[5] == 32u); /* version, counts, offsets */
        KTEST_CHECK(buf[24] == 'X' && buf[28] == 'A' && mod[0] == 3u && mod[1] == 0u && mod[2] == 0u);
    }
    b = (typeof(b)){KMS_ID_BLOB_EDID, 128, BAD_ADDRESS};
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_FAULT);
    card.enabled = false;
    b = (typeof(b)){KMS_ID_BLOB_MODE, 0, 0};
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_NOENT);
    b = (typeof(b)){0, 0, 0};
    KTEST_CHECK(kms_get_blob(&card, &b, &io) == KERR_NOENT);
}

static void test_planes_by_client(void) {
    struct kms_card card = lit_card();
    struct kms_client plain = {0}, universal = {.universal = true};
    uint32_t ids[4] = {0}, formats[4] = {0};
    struct { uint64_t ptr; uint32_t count, pad; } r = {(uintptr_t)ids, 4, 0};
    struct { uint32_t id, crtc, fb, possible, gamma, nformats; uint64_t formats; } p = {KMS_ID_PLANE};
    KTEST_CHECK(kms_get_plane_resources(&plain, &r, &io) == KERR_OK && r.count == 0u);
    r.count = 4;
    KTEST_CHECK(kms_get_plane_resources(&universal, &r, &io) == KERR_OK && r.count == 1u && ids[0] == KMS_ID_PLANE);
    KTEST_CHECK(kms_get_plane(&card, &p, &io) == KERR_OK && p.nformats == 2u && p.crtc == KMS_ID_CRTC);
    p.formats = (uintptr_t)formats;
    KTEST_CHECK(kms_get_plane(&card, &p, &io) == KERR_OK && formats[0] == 0x34325258u);
    p.id = KMS_ID_CRTC;
    KTEST_CHECK(kms_get_plane(&card, &p, &io) == KERR_NOENT);
}

int main(void) {
    KTEST_RUN(test_a_mode_as_linux_writes_it);
    KTEST_RUN(test_caps_and_unknown_caps);
    KTEST_RUN(test_client_caps);
    KTEST_RUN(test_resources_count_fill_and_fault);
    KTEST_RUN(test_connector_modes_all_or_none);
    KTEST_RUN(test_no_monitor_no_modes);
    KTEST_RUN(test_atomic_properties_only_for_atomic_clients);
    KTEST_RUN(test_the_wrong_object_is_refused);
    KTEST_RUN(test_property_values);
    KTEST_RUN(test_blobs);
    KTEST_RUN(test_planes_by_client);
    return ktest_failures();
}
