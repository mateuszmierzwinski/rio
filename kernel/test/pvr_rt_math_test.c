/* What a picture's size comes to in the tiling registers
 * (drivers/pvr/pvr_rt_math.h), reckoned by hand for this core: tiles of 16 by
 * 16, one sample a pixel and pass, the simple parameter format. */
#include "drivers/pvr/pvr_rt_math.h"

#include "core/errno.h"
#include "ktest.h"
#include "pvr_rogue_cr_defs.h"
#include "pvr_rogue_cr_defs_client.h"

static struct pvr_device core = {.features = {.has_simple_parameter_format_version = true,
                                              .simple_parameter_format_version = 2,
                                              .tile_size_x = 16,
                                              .tile_size_y = 16,
                                              .isp_samples_per_pixel = 1}};
static struct rogue_fwif_hwrtdata_common c;

#define GET(value, field) (((value) & ~(uint32_t)ROGUE_CR_##field##_CLRMSK) >> ROGUE_CR_##field##_SHIFT)

/* 1920 by 1080: 120 by 68 tiles (67.5), 30 by 18 macrotiles. */
static void test_full_hd(void) {
    KTEST_CHECK(pvr_rt_math(&core, 1920, 1080, 1, &c) == KERR_OK);
    KTEST_CHECK(GET(c.screen_pixel_max, PPP_SCREEN_PIXXMAX) == 1919 && GET(c.screen_pixel_max, PPP_SCREEN_PIXYMAX) == 1079);
    KTEST_CHECK(GET(c.te_screen, TE_SCREEN_XMAX) == 119 && GET(c.te_screen, TE_SCREEN_YMAX) == 67);
    KTEST_CHECK(GET(c.te_mtile1, TE_MTILE1_X1) == 30 && GET(c.te_mtile1, TE_MTILE1_X2) == 0);
    KTEST_CHECK(GET(c.te_mtile2, TE_MTILE2_Y1) == 18 && GET(c.te_mtile2, TE_MTILE2_Y3) == 0);
    KTEST_CHECK(c.mtile_stride == 540 && c.teaa == 0);
    KTEST_CHECK(GET(c.isp_mtile_size, ISP_MTILE_SIZE_X) == 30 && GET(c.isp_mtile_size, ISP_MTILE_SIZE_Y) == 18);
    KTEST_CHECK(c.multi_sample_ctl == 0x88 && c.flipped_multi_sample_ctl == 0x88);
}

/* Tiles come in pairs: one pixel is drawn in two by two. */
static void test_one_pixel(void) {
    KTEST_CHECK(pvr_rt_math(&core, 1, 1, 1, &c) == KERR_OK);
    KTEST_CHECK(c.screen_pixel_max == 0 && c.mtile_stride == 4);
    KTEST_CHECK(GET(c.te_screen, TE_SCREEN_XMAX) == 1 && GET(c.te_screen, TE_SCREEN_YMAX) == 1);
}

static void test_samples(void) {
    KTEST_CHECK(pvr_rt_math(&core, 64, 64, 4, &c) == KERR_OK);
    KTEST_CHECK(c.teaa == (ROGUE_CR_TE_AA_X_EN | ROGUE_CR_TE_AA_Y_EN));
    KTEST_CHECK(GET(c.isp_mtile_size, ISP_MTILE_SIZE_X) == 4 && GET(c.isp_mtile_size, ISP_MTILE_SIZE_Y) == 4);
    KTEST_CHECK(c.multi_sample_ctl == 0xeaa26e26u && c.flipped_multi_sample_ctl == 0x2a62aee6u);
    KTEST_CHECK(pvr_rt_math(&core, 64, 64, 2, &c) == KERR_OK && c.teaa == ROGUE_CR_TE_AA_Y_EN);
    KTEST_CHECK(c.multi_sample_ctl == 0x44ccu && c.flipped_multi_sample_ctl == 0xc44cu);
    KTEST_CHECK(pvr_rt_math(&core, 64, 64, 8, &c) == KERR_OK);
    KTEST_CHECK(pvr_rt_math(&core, 64, 64, 0, &c) == KERR_INVAL && pvr_rt_math(&core, 64, 64, 16, &c) == KERR_INVAL);
    KTEST_CHECK(pvr_rt_math(&core, 64, 64, ~0u, &c) == KERR_INVAL);
}

int main(void) {
    KTEST_RUN(test_full_hd);
    KTEST_RUN(test_one_pixel);
    KTEST_RUN(test_samples);
    return ktest_failures();
}
