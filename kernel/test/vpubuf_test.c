#include "core/vpubuf.h"

#include "ktest.h"

/* 1920x1088, what Big Buck Bunny's header says: the figures worked out by
 * hand from the firmware's rules. */
static void test_sizes_for_full_hd(void) {
    struct vpubuf_sizes s;
    vpubuf_sizes_h264(1920, 1088, &s);
    KTEST_CHECK(s.stride == 1920u);
    KTEST_CHECK(s.rows == 1088u);
    KTEST_CHECK(s.packed_luma == 2088960u);
    KTEST_CHECK(s.packed_chroma == 1044480u);
    KTEST_CHECK(s.shown_luma == 2088960u);
    KTEST_CHECK(s.shown == 3133440u);
    KTEST_CHECK(s.motion == 704512u); /* (128 * 68 + 16) * 80 = 697,600, to pages, a page more */
    KTEST_CHECK(s.luma_table == 73728u); /* 1088 * 2048 / 32 = 69,632 */
    KTEST_CHECK(s.chroma_table == 40960u); /* 1088 * 1024 / 32 = 34,816 */
}

/* A size that is no multiple of anything: every rounding is upward. */
static void test_sizes_round_up(void) {
    struct vpubuf_sizes s;
    vpubuf_sizes_h264(1280, 720, &s);
    KTEST_CHECK(s.rows == 736u);
    KTEST_CHECK(s.packed_luma == 1280u * 736u);
    KTEST_CHECK(s.packed_chroma == 640u * 736u);
    KTEST_CHECK(s.shown == 1280u * 720u * 3u / 2u);
    KTEST_CHECK(s.motion == 294912u); /* (80 * 45 + 16) * 80 = 289,280, to pages (290,816), a page more */
    KTEST_CHECK(s.luma_table == 36864u); /* 768 * 1280 / 32 = 30,720 */
    KTEST_CHECK(vpubuf_task_bytes(6789444u, 985464u) == 15549816u);
}

static void test_the_ring(void) {
    KTEST_CHECK(vpubuf_ring_room(1u << 20, 0, 0) == (1u << 20) - VPUBUF_MARGIN); /* empty */
    KTEST_CHECK(vpubuf_ring_room(1u << 20, 100, 50) == 0u); /* the writer just behind the reader: full */
    KTEST_CHECK(vpubuf_ring_room(1u << 20, 500000, 100) == 500000u - 100u - VPUBUF_MARGIN);
    KTEST_CHECK(vpubuf_ring_room(1u << 20, 100, 500000) == (1u << 20) - 499900u - VPUBUF_MARGIN);
    KTEST_CHECK(vpubuf_ring_advance(1u << 20, (1u << 20) - 10u, 30u) == 20u); /* round the end */
    KTEST_CHECK(vpubuf_ring_advance(1u << 20, 5u, 0u) == 5u);
}

int main(void) {
    KTEST_RUN(test_sizes_for_full_hd);
    KTEST_RUN(test_sizes_round_up);
    KTEST_RUN(test_the_ring);
    return ktest_failures();
}
