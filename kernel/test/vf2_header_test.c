/* The 40-pin header's table (core/vf2_header.h): every pad a program may
 * take is on it once, and none is a pad the board itself lives on. */
#include "core/vf2_header.h"

#include <string.h>

#include "ktest.h"

/* The v1.3b device tree's own pin groups, less the header's functions:
 * the power chip's bus and the camera's and codec's buses, the SD card and
 * eMMC, PCIe, the sound output, and the lines named by `gpios`. */
static const uint8_t the_boards_own[] = {2,  3,  16, 17, 19, 20, 7,  8,  9,  10, 11, 12, 62,
                                         21, 27, 29, 32, 33, 34, 41, 26, 28, 35, 15};

static void test_the_boards_own_pads_are_never_given(void) {
    for (uint32_t i = 0; i < sizeof the_boards_own; i++) {
        KTEST_CHECK(vf2_header_position_of(the_boards_own[i]) == 0);
    }
    KTEST_CHECK(vf2_header_position_of(5) == 0 && vf2_header_position_of(6) == 0); /* the console */
    KTEST_CHECK(vf2_header_position_of(64) == 0 && vf2_header_position_of(0xff) == 0);
}

static void test_each_pad_is_on_the_header_once(void) {
    uint32_t seen[64] = {0}, pads = 0, grounds = 0, power = 0;
    for (uint32_t p = 1; p <= VF2_HEADER_POSITIONS; p++) {
        const struct vf2_position *at = vf2_header_position(p);
        if (at->kind == VF2_PAD || at->kind == VF2_CONSOLE) {
            KTEST_CHECK(at->pad < 64 && seen[at->pad]++ == 0);
            pads += at->kind == VF2_PAD ? 1u : 0u;
        } else {
            KTEST_CHECK(at->pad == VF2_NO_PAD);
            grounds += at->kind == VF2_GROUND ? 1u : 0u;
            power += at->kind != VF2_GROUND ? 1u : 0u;
        }
    }
    KTEST_CHECK(pads == 26 && grounds == 8 && power == 4);
}

static void test_known_positions(void) {
    KTEST_CHECK(vf2_header_position(0) == NULL && vf2_header_position(41) == NULL);
    KTEST_CHECK(vf2_header_position_of(44) == 40 && vf2_header_position_of(63) == 35 && vf2_header_position_of(60) == 37);
    KTEST_CHECK(vf2_header_position_of(38) == 12 && vf2_header_position_of(58) == 3 && vf2_header_position_of(57) == 5);
    KTEST_CHECK(strcmp(vf2_header_position(19)->role, "SPI0 MOSI") == 0 && vf2_header_position(19)->pad == 52);
    KTEST_CHECK(vf2_header_position(8)->kind == VF2_CONSOLE && vf2_header_position(1)->kind == VF2_POWER_3V3);
    KTEST_CHECK(vf2_header_position(32)->pad == 46 && vf2_header_position(33)->pad == 59);
}

static void test_the_mask_is_every_pad_a_program_may_take(void) {
    uint64_t mask = vf2_header_mask();
    uint32_t bits = 0;
    for (uint32_t pad = 0; pad < 64; pad++) {
        bits += (mask >> pad) & 1u;
        KTEST_CHECK(((mask >> pad) & 1u) == (vf2_header_position_of(pad) != 0 ? 1u : 0u));
    }
    KTEST_CHECK(bits == 26 && (mask & (1ull << 44)) != 0 && (mask & (1ull << 61)) != 0);
    KTEST_CHECK((mask & ((1ull << 5) | (1ull << 6) | (1ull << 19) | (1ull << 20))) == 0);
}

int main(void) {
    KTEST_RUN(test_the_boards_own_pads_are_never_given);
    KTEST_RUN(test_each_pad_is_on_the_header_once);
    KTEST_RUN(test_known_positions);
    KTEST_RUN(test_the_mask_is_every_pad_a_program_may_take);
    return ktest_failures();
}
