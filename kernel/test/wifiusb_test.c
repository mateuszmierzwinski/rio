#include <string.h>

#include "core/wifiusb.h"
#include "ktest.h"

/* The adapter waiting for its firmware, as the board read it. */
static const uint8_t boot_config[] = {0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0xa0, 0xfa, 0x09, 0x04,
                                      0x00, 0x00, 0x02, 0xff, 0xff, 0xff, 0x00, 0x07, 0x05, 0x01, 0x02,
                                      0x00, 0x02, 0x00, 0x07, 0x05, 0x82, 0x02, 0x00, 0x02, 0x00};

static void test_which_adapters_are_known(void) {
    KTEST_CHECK(wifiusb_known(0xa69c, 0x8800) && wifiusb_known(0xa69c, 0x8801));
    KTEST_CHECK(!wifiusb_known(0xa69c, 0x88dc) && !wifiusb_known(0x045e, 0x8800));
}

static void test_the_boot_adapters_endpoints(void) {
    struct wifiusb_endpoints e;
    KTEST_CHECK(wifiusb_endpoints(boot_config, sizeof boot_config, &e));
    KTEST_CHECK(e.value == 1 && e.in == 0x82 && e.out == 0x01 && e.messages == 0);
    KTEST_CHECK(e.packet_in == 512 && e.packet_out == 512);
    KTEST_CHECK(!wifiusb_endpoints(boot_config, 24, &e)); /* cut before the IN endpoint */
    KTEST_CHECK(!wifiusb_endpoints(NULL, 0, &e));
}

/* A running adapter's shape: a Bluetooth interface first, then Wi-Fi with a second bulk OUT. */
static void test_a_message_endpoint_and_another_interface(void) {
    uint8_t c[80] = {0x09, 0x02, 0, 0, 0x02, 0x01};
    static const uint8_t rest[] = {0x09, 0x04, 0, 0, 2, 0xe0, 0x01, 0x01, 0, 0x07, 0x05, 0x84, 0x02, 0x00, 0x02, 0,
                                   0x07, 0x05, 0x05, 0x02, 0x00, 0x02, 0, 0x09, 0x04, 1, 0, 3, 0xff, 0xff, 0xff, 0,
                                   0x07, 0x05, 0x81, 0x02, 0x00, 0x02, 0, 0x07, 0x05, 0x02, 0x02, 0x00, 0x02, 0,
                                   0x07, 0x05, 0x03, 0x02, 0x00, 0x02, 0, 0x09, 0x04, 2, 0, 1, 0xff, 0, 0, 0,
                                   0x07, 0x05, 0x86, 0x02, 0x00, 0x02, 0};
    struct wifiusb_endpoints e;
    memcpy(c + 9, rest, sizeof rest);
    c[2] = (uint8_t)(9 + sizeof rest);
    KTEST_CHECK(wifiusb_endpoints(c, 9 + sizeof rest, &e));
    KTEST_CHECK(e.in == 0x81 && e.out == 0x02 && e.messages == 0x03 && e.packet_messages == 512);
    c[9 + 23 + 5] = 0x08; /* no interface of its maker's own with both ways... the third has only IN */
    KTEST_CHECK(!wifiusb_endpoints(c, 9 + sizeof rest, &e));
}

static void test_the_queue(void) {
    static uint8_t room[64];
    struct wifiusb_queue q;
    uint8_t out[32], big[40] = {0};
    wifiusb_queue_begin(&q, room, sizeof room);
    KTEST_CHECK(wifiusb_queue_next(&q) == 0 && wifiusb_queue_take(&q, out, sizeof out) == 0);
    KTEST_CHECK(wifiusb_queue_put(&q, WIFIUSB_BYTES, (const uint8_t *)"abc", 3));
    KTEST_CHECK(wifiusb_queue_put(&q, WIFIUSB_WENT, NULL, 0));
    KTEST_CHECK(wifiusb_queue_next(&q) == 4);
    KTEST_CHECK(wifiusb_queue_take(&q, out, 3) == 0); /* too little room: it stays */
    KTEST_CHECK(wifiusb_queue_take(&q, out, sizeof out) == 4 && out[0] == WIFIUSB_BYTES && memcmp(out + 1, "abc", 3) == 0);
    KTEST_CHECK(wifiusb_queue_take(&q, out, sizeof out) == 1 && out[0] == WIFIUSB_WENT);
    KTEST_CHECK(wifiusb_queue_put(&q, WIFIUSB_BYTES, big, sizeof big)); /* wraps round the room's end */
    KTEST_CHECK(!wifiusb_queue_put(&q, WIFIUSB_BYTES, big, sizeof big) && q.lost == 1); /* no room: the new one is lost */
    KTEST_CHECK(wifiusb_queue_take(&q, out, sizeof out) == 0); /* 41 bytes into 32 */
    KTEST_CHECK(q.packets == 1);
}

int main(void) {
    KTEST_RUN(test_which_adapters_are_known);
    KTEST_RUN(test_the_boot_adapters_endpoints);
    KTEST_RUN(test_a_message_endpoint_and_another_interface);
    KTEST_RUN(test_the_queue);
    return ktest_failures();
}
