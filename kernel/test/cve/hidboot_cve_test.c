/* HID boot reports from an attacker's side (plan E4.5): a USB device can be
 * anything plugged in (the BadUSB class; Linux's HID report parsing CVEs,
 * e.g. CVE-2022-20132, CVE-2023-1073: lengths trusted, out-of-bounds reads).
 * Each case: a short or long report is refused whole, nothing is read past
 * it, no state changes, and no report yields more events than the bound. */
#include "core/hidboot.h"

#include <stdlib.h>
#include <string.h>

#include "ktest.h"

static struct hidboot_key_event ev[HIDBOOT_EVENTS_MAX];

static void test_wrong_lengths_change_nothing(void) {
    struct hidboot_keyboard st = {.mods = 0x01, .keys = {0x04}};
    uint8_t *exact = malloc(7); /* a report one short: under ASan, a read past it is caught */
    memset(exact, 0x05, 7);
    KTEST_CHECK(hidboot_keyboard_report(&st, exact, 7, ev) == 0);
    KTEST_CHECK(hidboot_keyboard_report(&st, NULL, 8, ev) == 0);
    KTEST_CHECK(hidboot_keyboard_report(&st, exact, 0, ev) == 0);
    KTEST_CHECK(st.mods == 0x01 && st.keys[0] == 0x04);
    free(exact);
    struct hidboot_mouse_event m = {0};
    uint8_t *two = malloc(2);
    two[0] = 1, two[1] = 2;
    KTEST_CHECK(!hidboot_mouse_report(two, 2, &m) && !hidboot_mouse_report(NULL, 4, &m));
    free(two);
}

/* ErrorRollOver says nothing about what is held: no key is let go by it. */
static void test_rollover_is_ignored_whole(void) {
    struct hidboot_keyboard st = {.mods = 0, .keys = {0x04, 0x05}};
    const uint8_t rollover[8] = {0x02, 0, 1, 1, 1, 1, 1, 1};
    KTEST_CHECK(hidboot_keyboard_report(&st, rollover, 8, ev) == 0);
    KTEST_CHECK(st.keys[0] == 0x04 && st.keys[1] == 0x05 && st.mods == 0);
}

/* The worst a report can do is bounded: every modifier flipped, six keys let
 * go and six others pressed is 20, and repeats and error codes add nothing. */
static void test_events_are_bounded(void) {
    struct hidboot_keyboard st = {.mods = 0x00, .keys = {0x04, 0x05, 0x06, 0x07, 0x08, 0x09}};
    const uint8_t all[8] = {0xff, 0xff, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const uint8_t repeats[8] = {0, 0, 0x10, 0x10, 0x10, 0x02, 0x03, 0x10};
    KTEST_CHECK(hidboot_keyboard_report(&st, all, 8, ev) == HIDBOOT_EVENTS_MAX);
    memset(&st, 0, sizeof st);
    KTEST_CHECK(hidboot_keyboard_report(&st, repeats, 8, ev) == 1 && ev[0].usage == 0x10); /* once, and no error codes */
}

/* Every byte value as a usage, shifted or not: a keysym or 0, never a read
 * outside the tables. */
static void test_every_usage_maps_or_not(void) {
    uint32_t mapped = 0;
    for (uint32_t u = 0; u < 256u; u++) {
        mapped += hidboot_keysym((uint8_t)u, false) != 0 ? 1u : 0u;
        mapped += hidboot_keysym((uint8_t)u, true) != 0 ? 1u : 0u;
    }
    KTEST_CHECK(mapped > 100u && mapped < 200u);
}

int main(void) {
    KTEST_RUN(test_wrong_lengths_change_nothing);
    KTEST_RUN(test_rollover_is_ignored_whole);
    KTEST_RUN(test_events_are_bounded);
    KTEST_RUN(test_every_usage_maps_or_not);
    return ktest_failures();
}
