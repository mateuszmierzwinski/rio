/* Dumb buffers' geometry and framebuffers' checks (E2.8): Linux's refusals,
 * in Linux's order. */
#include "core/kmsfb.h"

#include "core/errno.h"
#include "ktest.h"

#define XR24 0x34325258u
#define AR24 0x34325241u
#define NV12 0x3231564eu

static void test_a_good_dumb_buffer(void) {
    struct kmsfb_dumb d = {.height = 720, .width = 1280, .bpp = 32, .handle = 9, .pitch = 9, .size = 9};
    KTEST_CHECK(kmsfb_dumb_geometry(&d) == KERR_OK);
    KTEST_CHECK(d.pitch == 5120u && d.size == 5120u * 720u && d.handle == 0u);
    d = (struct kmsfb_dumb){.height = 3, .width = 3, .bpp = 24};
    KTEST_CHECK(kmsfb_dumb_geometry(&d) == KERR_OK && d.pitch == 64u && d.size == 4096u); /* aligned, a page */
}

static void test_dumb_refusals(void) {
    const struct kmsfb_dumb bad[] = {
        {.height = 0, .width = 64, .bpp = 32},          {.height = 64, .width = 0, .bpp = 32},
        {.height = 64, .width = 64, .bpp = 0},          {.height = 64, .width = 64, .bpp = 0xfffffffeu},
        {.height = 2, .width = 0x80000000u, .bpp = 32}, {.height = 0x10000u, .width = 0x10000u, .bpp = 32},
    };
    for (uint32_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        struct kmsfb_dumb d = bad[i];
        d.size = 77;
        KTEST_CHECK(kmsfb_dumb_geometry(&d) == KERR_INVAL && d.size == 0u && d.pitch == 0u);
    }
}

static void test_a_dumb_buffer_past_the_limit(void) {
    struct kmsfb_dumb d = {.height = 4096, .width = 4096, .bpp = 32};
    KTEST_CHECK(kmsfb_dumb_geometry(&d) == KERR_NOMEM);
}

/* One buffer, handle 5, of 1280x720 pixels. */
static bool lookup(void *ctx, uint32_t handle, uint64_t *size) {
    (void)ctx;
    *size = 5120u * 720u;
    return handle == 5u;
}

static struct kmsfb_cmd2 good(void) {
    return (struct kmsfb_cmd2){.width = 1280, .height = 720, .pixel_format = XR24, .handles = {5}, .pitches = {5120}};
}

static int32_t check_with(struct kmsfb_cmd2 r) {
    return kmsfb_check(&r, lookup, NULL);
}

static void test_a_good_framebuffer(void) {
    struct kmsfb_cmd2 r = good();
    KTEST_CHECK(check_with(r) == KERR_OK);
    r.pixel_format = AR24;
    r.flags = 2; /* modifiers, linear */
    KTEST_CHECK(check_with(r) == KERR_OK);
}

static void test_framebuffer_refusals(void) {
    struct kmsfb_cmd2 r;
    r = good(), r.flags = 8;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* unknown flag */
    r = good(), r.width = 0;
    KTEST_CHECK(check_with(r) == KERR_INVAL);
    r = good(), r.width = 4096;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* past the card's limit */
    r = good(), r.pixel_format = NV12;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* not the plane's */
    r = good(), r.handles[0] = 0;
    KTEST_CHECK(check_with(r) == KERR_INVAL);
    r = good(), r.pitches[0] = 4;
    KTEST_CHECK(check_with(r) == KERR_INVAL);
    r = good(), r.modifier[0] = 1;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* a modifier without the flag */
    r = good(), r.flags = 2, r.modifier[0] = 0x0100000000000001ull;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* not linear */
    r = good(), r.flags = 2, r.handles[1] = 5;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* a second plane the format has not */
    r = good(), r.handles[1] = 5;
    KTEST_CHECK(check_with(r) == KERR_OK); /* without the flag, left over and ignored */
    r = good(), r.offsets[0] = 0xffffff00u;
    KTEST_CHECK(check_with(r) == KERR_RANGE);
    r = good(), r.handles[0] = 6;
    KTEST_CHECK(check_with(r) == KERR_NOENT);
    r = good(), r.offsets[0] = 4096;
    KTEST_CHECK(check_with(r) == KERR_INVAL); /* past the buffer's end */
}

static void test_the_old_request(void) {
    struct kmsfb_cmd legacy = {.width = 1280, .height = 720, .pitch = 5120, .bpp = 32, .depth = 24, .handle = 5};
    struct kmsfb_cmd2 r;
    KTEST_CHECK(kmsfb_from_legacy(&legacy, &r) == KERR_OK && r.pixel_format == XR24 && check_with(r) == KERR_OK);
    legacy.depth = 32;
    KTEST_CHECK(kmsfb_from_legacy(&legacy, &r) == KERR_OK && r.pixel_format == AR24);
    legacy.bpp = 16;
    legacy.depth = 16;
    KTEST_CHECK(kmsfb_from_legacy(&legacy, &r) == KERR_INVAL);
}

int main(void) {
    KTEST_RUN(test_a_good_dumb_buffer);
    KTEST_RUN(test_dumb_refusals);
    KTEST_RUN(test_a_dumb_buffer_past_the_limit);
    KTEST_RUN(test_a_good_framebuffer);
    KTEST_RUN(test_framebuffer_refusals);
    KTEST_RUN(test_the_old_request);
    return ktest_failures();
}
