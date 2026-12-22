/* Boot reports as /dev/hid's records (core/hidinput.h). */
#include "core/hidinput.h"

#include <string.h>

#include "ktest.h"

static struct hidinput_queue q;

static uint32_t type(struct hidinput_keyboard *kb, uint8_t mods, uint8_t key) {
    const uint8_t report[8] = {mods, 0, key, 0, 0, 0, 0, 0};
    return hidinput_keyboard(kb, 7u, report, sizeof report, &q);
}

static bool next_key(uint32_t keysym, bool down) {
    struct hidinput_record r;
    return hidinput_take(&q, &r) && r.kind == HIDINPUT_KEY && r.keysym == keysym &&
           r.down == (down ? 1u : 0u) && r.device == 7u;
}

static void test_a_shifted_key_is_released_as_it_was_pressed(void) {
    static struct hidinput_keyboard kb;
    memset(&q, 0, sizeof q);
    memset(&kb, 0, sizeof kb);
    KTEST_CHECK(type(&kb, 0x02, 0x04) == 2); /* Shift, then 'A' */
    KTEST_CHECK(type(&kb, 0x00, 0x04) == 1); /* Shift let go first */
    KTEST_CHECK(type(&kb, 0x00, 0x00) == 1); /* then the key */
    KTEST_CHECK(next_key(0xffe1, true) && next_key('A', true) && next_key(0xffe1, false));
    KTEST_CHECK(next_key('A', false)); /* not 'a': the press said 'A' */
    KTEST_CHECK(q.count == 0);
}

static void test_a_usage_without_a_keysym_says_nothing(void) {
    static struct hidinput_keyboard kb;
    memset(&q, 0, sizeof q);
    memset(&kb, 0, sizeof kb);
    KTEST_CHECK(type(&kb, 0, 0x32) == 0 && type(&kb, 0, 0) == 0 && q.count == 0); /* non-US # */
}

static void test_the_mouse_in_rfb_order(void) {
    const uint8_t right_held[4] = {0x02, 0x03, 0xfe, 0x01}, middle[3] = {0x04, 0, 0};
    struct hidinput_record r;
    memset(&q, 0, sizeof q);
    KTEST_CHECK(hidinput_mouse(2u, right_held, 4, &q) && hidinput_take(&q, &r));
    KTEST_CHECK(r.kind == HIDINPUT_POINTER && r.dx == 3 && r.dy == -2 && r.wheel == 1);
    KTEST_CHECK(r.buttons == 4u && r.device == 2u); /* right is RFB's bit 2 */
    KTEST_CHECK(hidinput_mouse(2u, middle, 3, &q) && hidinput_take(&q, &r) && r.buttons == 2u);
}

static void test_the_queue_keeps_the_newest(void) {
    const uint8_t move[3] = {0, 1, 0};
    struct hidinput_record r;
    memset(&q, 0, sizeof q);
    for (int32_t i = 0; i < (int32_t)HIDINPUT_QUEUE + 5; i++) {
        uint8_t m[3] = {0, (uint8_t)(i & 0x7f), 0};
        (void)hidinput_mouse(1u, i < 5 ? move : m, 3, &q);
    }
    KTEST_CHECK(q.count == HIDINPUT_QUEUE && q.lost == 5u);
    KTEST_CHECK(hidinput_take(&q, &r) && r.dx == 5); /* the five oldest went */
}

int main(void) {
    KTEST_RUN(test_a_shifted_key_is_released_as_it_was_pressed);
    KTEST_RUN(test_a_usage_without_a_keysym_says_nothing);
    KTEST_RUN(test_the_mouse_in_rfb_order);
    KTEST_RUN(test_the_queue_keeps_the_newest);
    return ktest_failures();
}
