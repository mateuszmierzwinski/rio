/* The display card's commits (E2.9): each refusal as vkms gave it
 * (refs/minikern/2026-12-21-kms-vkms.txt, the commits section). */
#include "core/kmsatomic.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

#define PROP(p) ((uint32_t)(p) + 1u)
#define FB 70u
#define MODE_BLOB 80u
#define OTHER_MODE_BLOB 81u

static const struct display_timing p720 = {74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, true, true, 4};
static const struct display_timing p1080 = {148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, true, true, 16};

static bool fb_of(void *ctx, uint32_t id, uint32_t *w, uint32_t *h) {
    (void)ctx;
    *w = 1280;
    *h = 720;
    return id == FB;
}

static bool mode_of(void *ctx, uint32_t id, struct kms_modeinfo *out) {
    (void)ctx;
    kms_modeinfo_from(id == MODE_BLOB ? &p720 : &p1080, false, false, out);
    return id == MODE_BLOB || id == OTHER_MODE_BLOB;
}

static const struct kms_atomic_ports ports = {NULL, fb_of, mode_of};

/* The console's state with the plane on our framebuffer, as a commit would set it. */
static struct kms_state showing(void) {
    struct kms_state s;
    kms_state_console(&s, 1280, 720);
    s.plane.fb = FB;
    return s;
}

static int32_t set(struct kms_state *s, uint32_t obj, enum kms_prop p, uint64_t v) {
    return kms_atomic_set(s, obj, PROP(p), v, &p720, &ports);
}

static int32_t check(const struct kms_state *now, uint32_t flags) {
    struct kms_state old;
    kms_state_console(&old, 1280, 720);
    return kms_atomic_check(&old, now, flags, &p720, &ports);
}

static void test_flags(void) {
    KTEST_CHECK(kms_atomic_flags(KMS_ATOMIC_PAGE_FLIP_EVENT | KMS_ATOMIC_NONBLOCK) == KERR_OK);
    KTEST_CHECK(kms_atomic_flags(0x8000) == KERR_INVAL);
    KTEST_CHECK(kms_atomic_flags(KMS_ATOMIC_TEST_ONLY | KMS_ATOMIC_PAGE_FLIP_EVENT) == KERR_INVAL);
    KTEST_CHECK(kms_atomic_flags(KMS_ATOMIC_PAGE_FLIP_ASYNC) == KERR_INVAL);
}

static void test_a_flip_passes(void) {
    struct kms_state s;
    kms_state_console(&s, 1280, 720);
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_FB_ID, FB) == KERR_OK);
    KTEST_CHECK(check(&s, KMS_ATOMIC_PAGE_FLIP_EVENT) == KERR_OK);
    KTEST_CHECK(!kms_atomic_is_modeset(&s, &s));
}

static void test_what_is_not_there(void) {
    struct kms_state s = showing();
    KTEST_CHECK(set(&s, 99999, KMS_P_FB_ID, FB) == KERR_NOENT);
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_FB_ID, FB) == KERR_NOENT);   /* a plane's property on the CRTC */
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_FB_ID, 999999) == KERR_INVAL); /* no such framebuffer */
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_CRTC_ID, 5) == KERR_INVAL);
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_ACTIVE, 2) == KERR_INVAL);   /* out of its range */
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_TYPE, 1) == KERR_INVAL);    /* immutable */
    KTEST_CHECK(set(&s, KMS_ID_CONNECTOR, KMS_P_DPMS, 0) == KERR_INVAL); /* not through a commit */
}

static void test_the_plane(void) {
    struct kms_state s = showing();
    s.plane.src_w = 1288u << 16;
    KTEST_CHECK(check(&s, 0) == KERR_NOSPC); /* past the framebuffer */
    s = showing(), s.plane.crtc_w = 640;
    KTEST_CHECK(check(&s, 0) == KERR_RANGE); /* short of the CRTC */
    s = showing(), s.plane.crtc_x = 8;
    KTEST_CHECK(check(&s, 0) == KERR_RANGE); /* moved */
    s = showing(), s.plane.crtc = 0;
    KTEST_CHECK(check(&s, 0) == KERR_INVAL); /* a framebuffer and no CRTC */
    s = showing(), s.plane.fb = 0, s.plane.crtc = 0;
    KTEST_CHECK(check(&s, 0) == KERR_OK); /* the plane off */
}

/* Off and on: each a modeset; on needs the mode, the connector. */
static void test_modesets(void) {
    struct kms_state s = showing();
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_ACTIVE, 0) == KERR_OK);
    KTEST_CHECK(check(&s, 0) == KERR_INVAL);
    KTEST_CHECK(check(&s, KMS_ATOMIC_ALLOW_MODESET) == KERR_OK);
    KTEST_CHECK(check(&s, KMS_ATOMIC_ALLOW_MODESET | KMS_ATOMIC_PAGE_FLIP_EVENT) == KERR_INVAL); /* off: no vsync */
    s = showing();
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_MODE_ID, MODE_BLOB) == KERR_OK && check(&s, 0) == KERR_OK);
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_MODE_ID, OTHER_MODE_BLOB) == KERR_INVAL); /* not the mode it runs */
    s = showing();
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_MODE_ID, 0) == KERR_OK);
    KTEST_CHECK(check(&s, KMS_ATOMIC_ALLOW_MODESET) == KERR_INVAL); /* active without a mode */
    s = showing();
    KTEST_CHECK(set(&s, KMS_ID_CONNECTOR, KMS_P_CRTC_ID, 0) == KERR_OK);
    KTEST_CHECK(check(&s, KMS_ATOMIC_ALLOW_MODESET) == KERR_INVAL); /* on, and no connector */
}

static void test_ranges_signed_and_not(void) {
    struct kms_state s = showing();
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_IN_FENCE_FD, (uint64_t)-1) == KERR_OK);
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_IN_FENCE_FD, (uint64_t)-2) == KERR_INVAL);
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_CRTC_X, (uint64_t)-5) == KERR_OK);
    KTEST_CHECK(set(&s, KMS_ID_CRTC, KMS_P_OUT_FENCE_PTR, 0xffffffffffff0000ull) == KERR_OK);
    KTEST_CHECK(set(&s, KMS_ID_PLANE, KMS_P_SRC_W, 1ull << 33) == KERR_INVAL);
}

int main(void) {
    KTEST_RUN(test_flags);
    KTEST_RUN(test_a_flip_passes);
    KTEST_RUN(test_what_is_not_there);
    KTEST_RUN(test_the_plane);
    KTEST_RUN(test_modesets);
    KTEST_RUN(test_ranges_signed_and_not);
    return ktest_failures();
}
