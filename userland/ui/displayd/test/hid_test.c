/* /dev/hid's records into displayd's input handlers (src/hid.h). */
#include "hid.h"

#include <stddef.h>
#include <string.h>

#include "check.h"

#define CALLS 32

static struct {
    int32_t x[CALLS], y[CALLS];
    uint32_t buttons[CALLS], keysym[CALLS];
    bool down[CALLS], is_key[CALLS];
    int n;
} got;

static void on_pointer(void *ctx, int32_t x, int32_t y, uint32_t buttons) {
    (void)ctx;
    if (got.n < CALLS) {
        got.x[got.n] = x, got.y[got.n] = y, got.buttons[got.n] = buttons, got.is_key[got.n] = false;
        got.n++;
    }
}

static void on_key(void *ctx, uint32_t keysym, bool down) {
    (void)ctx;
    if (got.n < CALLS) {
        got.keysym[got.n] = keysym, got.down[got.n] = down, got.is_key[got.n] = true;
        got.n++;
    }
}

static const struct input_handler handler = {on_pointer, on_key, NULL, NULL};

static struct hid_pointer screen(int32_t x, int32_t y) {
    memset(&got, 0, sizeof got);
    return (struct hid_pointer){.x = x, .y = y, .width = 1280, .height = 720};
}

static void test_motion_moves_from_where_the_pointer_is(void) {
    struct hid_pointer p = screen(100, 200);
    hid_apply(&p, &(struct hid_record){.kind = HID_POINTER, .dx = 10, .dy = -5, .buttons = 1}, &handler);
    CHECK(got.n == 1 && got.x[0] == 110 && got.y[0] == 195 && got.buttons[0] == 1u);
    CHECK(p.x == 110 && p.y == 195 && p.buttons == 1u);
}

static void test_the_pointer_stays_on_the_screen(void) {
    struct hid_pointer p = screen(3, 715);
    hid_apply(&p, &(struct hid_record){.kind = HID_POINTER, .dx = -127, .dy = 127}, &handler);
    CHECK(got.x[0] == 0 && got.y[0] == 719);
    hid_apply(&p, &(struct hid_record){.kind = HID_POINTER, .dx = 5}, &handler);
    CHECK(got.x[1] == 5); /* not 5 past where the clamp put it */
    p = screen(INT32_MAX, INT32_MAX);
    hid_apply(&p, &(struct hid_record){.kind = HID_POINTER, .dx = 127, .dy = 127, .buttons = 0xff}, &handler);
    CHECK(got.x[0] == 1279 && got.y[0] == 719 && got.buttons[0] == 7u); /* only the three buttons */
}

static void test_a_wheel_turn_is_a_press_and_a_release(void) {
    struct hid_pointer p = screen(50, 60);
    hid_apply(&p, &(struct hid_record){.kind = HID_POINTER, .wheel = -2, .buttons = 1}, &handler);
    CHECK(got.n == 5); /* the motion, then two turns towards the user */
    CHECK(got.buttons[1] == (1u | HID_WHEEL_TOWARDS) && got.buttons[2] == 1u);
    CHECK(got.buttons[3] == (1u | HID_WHEEL_TOWARDS) && got.buttons[4] == 1u && got.x[4] == 50);
    p = screen(0, 0);
    hid_apply(&p, &(struct hid_record){.kind = HID_POINTER, .wheel = 1000}, &handler);
    CHECK(got.n == 1 + 2 * HID_WHEEL_TURNS_MAX && got.buttons[1] == HID_WHEEL_AWAY);
}

static void test_keys_and_strangers(void) {
    struct hid_pointer p = screen(0, 0);
    hid_apply(&p, &(struct hid_record){.kind = HID_KEY, .keysym = 'B', .down = 1}, &handler);
    hid_apply(&p, &(struct hid_record){.kind = HID_KEY, .keysym = 'B', .down = 0}, &handler);
    hid_apply(&p, &(struct hid_record){.kind = 99, .dx = 5}, &handler);
    CHECK(got.n == 2 && got.is_key[0] && got.keysym[0] == 'B' && got.down[0] && !got.down[1]);
}

int main(void) {
    RUN(test_motion_moves_from_where_the_pointer_is);
    RUN(test_the_pointer_stays_on_the_screen);
    RUN(test_a_wheel_turn_is_a_press_and_a_release);
    RUN(test_keys_and_strangers);
    return check_failures != 0;
}
