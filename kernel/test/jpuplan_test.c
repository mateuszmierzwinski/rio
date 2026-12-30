/* jpuplan: what the JPEG unit is told for a picture, worked out from its headers. */
#include "core/jpuplan.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"
#include "jpeghdr_pictures.h"

static void test_a_picture_halved_both_ways(void) {
    struct jpeg_header h;
    struct jpu_plan p;
    KTEST_CHECK(jpeg_header_parse(PICTURE_420, sizeof PICTURE_420, &h) == KERR_OK);
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_420, &p) == KERR_OK);
    KTEST_CHECK(p.mcu_info == 0x000cd255u && p.pic_ctrl == 0x61c0u && p.op_info == 4u && p.dpb_config == 2u);
    KTEST_CHECK(p.width == 16 && p.height == 16 && p.pic_size == (16u << 16 | 16u));
    KTEST_CHECK(p.luma_stride == 16 && p.chroma_stride == 16 && p.luma_bytes == 256 && p.chroma_bytes == 128);
    KTEST_CHECK(p.stream_end == 768u && p.stream_ctrl == (0x80000000u | 3u)); /* 698 bytes: three pages, and all of it */
    h.width = 1920, h.height = 1080;
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_420, &p) == KERR_OK && p.height == 1088 && p.pic_size == (1920u << 16 | 1088u));
    KTEST_CHECK(p.luma_bytes == 1920u * 1088u && p.chroma_bytes == 1920u * 544u);
}

static void test_other_samplings(void) {
    struct jpeg_header h;
    struct jpu_plan p;
    KTEST_CHECK(jpeg_header_parse(PICTURE_422, sizeof PICTURE_422, &h) == KERR_OK && jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK);
    KTEST_CHECK(p.mcu_info == 0x0008d155u && p.width == 32 && p.height == 8 && p.chroma_bytes == 32u * 8u);
    h.height = 1080, h.width = 1920;
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && p.height == 1080); /* whole MCUs already: eight rows each */
    h.component[0].h = 1; /* 4:4:4 */
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && p.op_info == 8u && p.chroma_stride == 2u * p.width);
    KTEST_CHECK((p.mcu_info >> 17) == 3u && p.chroma_bytes == 2u * p.luma_bytes);
    KTEST_CHECK(jpeg_header_parse(PICTURE_GREY, sizeof PICTURE_GREY, &h) == KERR_OK && jpu_plan_make(&h, sizeof PICTURE_GREY, &p) == KERR_NOSYS);
}

/* The unit's own scaling: the output a half, a quarter or an eighth each way; not for a small picture. */
static void test_scaled_down(void) {
    struct jpeg_header h;
    struct jpu_plan p;
    KTEST_CHECK(jpeg_header_parse(PICTURE_422, sizeof PICTURE_422, &h) == KERR_OK);
    h.width = 1920, h.height = 1080;
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && p.scl_info == 0);
    KTEST_CHECK(jpu_plan_scale(&p, 1) && p.scl_info == 0x15u && p.width == 960 && p.height == 540);
    KTEST_CHECK(p.pic_size == (1920u << 16 | 1080u) && p.luma_bytes == 960u * 540u && p.chroma_bytes == 960u * 540u && p.chroma_stride == 960);
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && jpu_plan_scale(&p, 3) && p.scl_info == 0x1fu && p.width == 240 && p.height == 135);
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && !jpu_plan_scale(&p, 0) && !jpu_plan_scale(&p, 4) && p.width == 1920);
    h.component[0].v = 2; /* 4:2:0: half as many chroma rows */
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && jpu_plan_scale(&p, 1) && p.height == 544 && p.chroma_bytes == 960u * 272u);
    h.width = 120, h.height = 96;
    KTEST_CHECK(jpu_plan_make(&h, sizeof PICTURE_422, &p) == KERR_OK && !jpu_plan_scale(&p, 1) && p.scl_info == 0 && p.width == 128);
}

static void test_where_the_data_begins(void) {
    struct jpeg_header h;
    struct jpu_plan p;
    KTEST_CHECK(jpeg_header_parse(PICTURE_420, sizeof PICTURE_420, &h) == KERR_OK);
    h.data_at = 0x263;
    KTEST_CHECK(jpu_plan_make(&h, 4096, &p) == KERR_OK && p.page == 2 && p.word == 24 && p.bit == 24 && p.half_mark == 64);
    h.data_at = 0x1f1;
    KTEST_CHECK(jpu_plan_make(&h, 4096, &p) == KERR_OK && p.page == 1 && p.word == 60 + 64 && p.bit == 8 && p.half_mark == 0);
    KTEST_CHECK(jpu_plan_make(&h, 0x1f1, &p) == KERR_INVAL); /* the data would begin at the file's end */
    h.data_at = 0;
    KTEST_CHECK(jpu_plan_make(&h, 4096, &p) == KERR_INVAL);
    h.data_at = 0x263, h.component[1].dc = 2;
    KTEST_CHECK(jpu_plan_make(&h, 4096, &p) == KERR_NOSYS); /* a third table: the unit's word has one bit a component */
}

/* The standard's luminance DC table: no 1-bit code, one of 2 bits, five of 3, then one of each length to 9. */
static void test_a_huffman_tables_words(void) {
    struct jpeg_header h = {0};
    uint32_t min[JPU_HUFF_LENGTHS], max[JPU_HUFF_LENGTHS], ptr[JPU_HUFF_LENGTHS];
    jpeg_header_standard_tables(&h);
    jpu_plan_huffman(&h.dc[0], min, max, ptr);
    KTEST_CHECK(min[0] == 0xffffffffu && max[0] == 0xffffffffu && ptr[0] == 0xffffffffu);
    KTEST_CHECK(min[1] == 0 && max[1] == 0 && ptr[1] == 0);
    KTEST_CHECK(min[2] == 2 && max[2] == 6 && ptr[2] == 1);
    KTEST_CHECK(min[3] == 14 && max[3] == 14 && ptr[3] == 6);
    KTEST_CHECK(min[8] == 510 && max[8] == 510 && ptr[8] == 11 && min[9] == 0xffffffffu);
    jpu_plan_huffman(&h.ac[0], min, max, ptr);
    KTEST_CHECK(min[15] == 0xffffff82u && max[15] == 0xfffffffeu && ptr[15] == 37); /* 125 codes of 16 bits: the top bit carried up */
    h.ac[0].present = false;
    jpu_plan_huffman(&h.ac[0], min, max, ptr);
    KTEST_CHECK(min[15] == 0xffffffffu && ptr[3] == 0xffffffffu); /* a table that is not there: nothing in it */
    KTEST_CHECK(jpu_plan_symbol_word(0x21) == 0x21u && jpu_plan_symbol_word(0xf0) == 0xfffffff0u);
}

int main(void) {
    KTEST_RUN(test_a_picture_halved_both_ways);
    KTEST_RUN(test_other_samplings);
    KTEST_RUN(test_scaled_down);
    KTEST_RUN(test_where_the_data_begins);
    KTEST_RUN(test_a_huffman_tables_words);
    return ktest_failures();
}
