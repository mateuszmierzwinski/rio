/* USB 2.0 hubs (core/usbhub.h): the board's VIA hub's descriptor, routes,
 * speeds and when a transaction translator is needed. */
#include "core/usbhub.h"

#include "ktest.h"

/* A 4-port hub like the VL805's (2109:3431): per-port power switching, TT
 * think time 8 FS bit times (01), 100 ms to power good (50 x 2 ms). */
static const uint8_t via_hub[9] = {9, 0x29, 4, 0x29, 0x00, 50, 100, 0x00, 0xff};

/* A SuperSpeed hub's descriptor (USB 3.2, 10.15.2.1): type 0x2a, 12 bytes,
 * four ports, 100 ms to power good; the bytes where a USB 2 hub keeps its
 * think time mean something else and are not read as one. */
static const uint8_t super_hub[12] = {12, 0x2a, 4, 0xe9, 0x00, 50, 0, 10, 0x90, 0x01, 0x00, 0x00};

static void test_a_superspeed_hub(void) {
    struct usbhub_descriptor d;
    KTEST_CHECK(usbhub_parse(super_hub, sizeof super_hub, &d));
    KTEST_CHECK(d.super && d.ports == 4u && d.power_on_ms == 100u && d.think_time == 0u);
    KTEST_CHECK(!usbhub_parse(super_hub, 11u, &d));
}

static void test_the_boards_hub(void) {
    struct usbhub_descriptor d;
    KTEST_CHECK(usbhub_parse(via_hub, sizeof via_hub, &d));
    KTEST_CHECK(d.ports == 4u && d.power_on_ms == 100u && d.think_time == 1u && !d.super);
}

static void test_routes(void) {
    uint32_t route = 0;
    KTEST_CHECK(usbhub_route(0, 0, 3, &route) && route == 0x3u);           /* a hub on a root port */
    KTEST_CHECK(usbhub_route(0x3u, 1, 15, &route) && route == 0xf3u);      /* a hub on its port 3 */
    KTEST_CHECK(usbhub_route(0x4321u, 4, 2, &route) && route == 0x24321u); /* the fifth tier */
    KTEST_CHECK(!usbhub_route(0, 5, 1, &route) && !usbhub_route(0, 0, 0, &route) &&
                !usbhub_route(0, 0, 16, &route));
}

static void test_speeds_and_translators(void) {
    KTEST_CHECK(usbhub_speed(USBHUB_STATUS_CONNECTION | USBHUB_STATUS_LOW_SPEED) == 2u);
    KTEST_CHECK(usbhub_speed(USBHUB_STATUS_CONNECTION | USBHUB_STATUS_HIGH_SPEED) == 3u);
    KTEST_CHECK(usbhub_speed(USBHUB_STATUS_CONNECTION) == 1u);
    KTEST_CHECK(usbhub_needs_tt(3, 2) && usbhub_needs_tt(3, 1) && !usbhub_needs_tt(3, 3));
    KTEST_CHECK(!usbhub_needs_tt(1, 2) && !usbhub_needs_tt(1, 1)); /* a full-speed hub has none */
}

int main(void) {
    KTEST_RUN(test_the_boards_hub);
    KTEST_RUN(test_a_superspeed_hub);
    KTEST_RUN(test_routes);
    KTEST_RUN(test_speeds_and_translators);
    return ktest_failures();
}
