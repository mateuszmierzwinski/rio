/* HID boot-protocol reports (core/hidboot.h): typing, modifiers, the mouse. */
#include "core/hidboot.h"

#include <string.h>

#include "ktest.h"

static struct hidboot_key_event ev[HIDBOOT_EVENTS_MAX];

static uint32_t feed(struct hidboot_keyboard *st, uint8_t mods, uint8_t k0, uint8_t k1) {
    const uint8_t report[8] = {mods, 0, k0, k1, 0, 0, 0, 0};
    return hidboot_keyboard_report(st, report, sizeof report, ev);
}

static void test_typing_a_then_b(void) {
    struct hidboot_keyboard st;
    memset(&st, 0, sizeof st);
    KTEST_CHECK(feed(&st, 0, 0x04, 0) == 1 && ev[0].usage == 0x04 && ev[0].down);           /* a down */
    KTEST_CHECK(feed(&st, 0, 0x04, 0x05) == 1 && ev[0].usage == 0x05 && ev[0].down);        /* b down, a held */
    KTEST_CHECK(feed(&st, 0, 0x05, 0) == 1 && ev[0].usage == 0x04 && !ev[0].down);          /* a up: b moved slot */
    KTEST_CHECK(feed(&st, 0, 0, 0) == 1 && ev[0].usage == 0x05 && !ev[0].down);             /* b up */
    KTEST_CHECK(feed(&st, 0, 0, 0) == 0);                                                    /* nothing changed */
}

static void test_modifiers_are_keys_too(void) {
    struct hidboot_keyboard st;
    memset(&st, 0, sizeof st);
    KTEST_CHECK(feed(&st, 0x02, 0x04, 0) == 2 && ev[0].usage == 0xe1 && ev[0].down && ev[1].usage == 0x04);
    KTEST_CHECK(hidboot_shifted(st.mods) && hidboot_keysym(0x04, hidboot_shifted(st.mods)) == 'A');
    KTEST_CHECK(feed(&st, 0x00, 0, 0) == 2 && ev[0].usage == 0xe1 && !ev[0].down && !ev[1].down); /* releases first */
}

static void test_the_us_layout(void) {
    KTEST_CHECK(hidboot_keysym(0x04, false) == 'a' && hidboot_keysym(0x1d, false) == 'z');
    KTEST_CHECK(hidboot_keysym(0x1e, false) == '1' && hidboot_keysym(0x1e, true) == '!');
    KTEST_CHECK(hidboot_keysym(0x27, false) == '0' && hidboot_keysym(0x2c, false) == ' ');
    KTEST_CHECK(hidboot_keysym(0x38, true) == '?' && hidboot_keysym(0x34, true) == '"');
    KTEST_CHECK(hidboot_keysym(0x28, false) == 0xff0d && hidboot_keysym(0x29, false) == 0xff1b); /* Return, Escape */
    KTEST_CHECK(hidboot_keysym(0x2a, false) == 0xff08 && hidboot_keysym(0x52, false) == 0xff52); /* BackSpace, Up */
    KTEST_CHECK(hidboot_keysym(0x3a, false) == 0xffbe && hidboot_keysym(0xe1, false) == 0xffe1); /* F1, Shift_L */
    KTEST_CHECK(hidboot_keysym(0x46, false) == 0xff61 && hidboot_keysym(0x46, true) == 0xff61); /* Print Screen: starts the screenshot tool */
    KTEST_CHECK(hidboot_keysym(0x32, false) == 0 && hidboot_keysym(0x00, false) == 0 && hidboot_keysym(0xff, true) == 0);
}

static void test_the_mouse(void) {
    const uint8_t plain[3] = {0x01, 0x05, 0xfb}, wheel[4] = {0x02, 0x80, 0x7f, 0xff};
    struct hidboot_mouse_event m;
    KTEST_CHECK(hidboot_mouse_report(plain, 3, &m) && m.buttons == 1 && m.dx == 5 && m.dy == -5 && m.wheel == 0);
    KTEST_CHECK(hidboot_mouse_report(wheel, 4, &m) && m.buttons == 2 && m.dx == -128 && m.dy == 127 && m.wheel == -1);
}

int main(void) {
    KTEST_RUN(test_typing_a_then_b);
    KTEST_RUN(test_modifiers_are_keys_too);
    KTEST_RUN(test_the_us_layout);
    KTEST_RUN(test_the_mouse);
    return ktest_failures();
}
