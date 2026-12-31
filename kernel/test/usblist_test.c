#include "core/usblist.h"

#include <string.h>

#include "ktest.h"

/* A webcam's shape: video control and streaming, then audio control and streaming with an
 * alternate setting. */
static const uint8_t WEBCAM[] = {
    9, 2, 54, 0, 4, 1, 0, 0x80, 250,          /* configuration, 54 bytes in all */
    9, 4, 0, 0, 1, 0x0e, 1, 0, 0,             /* interface 0: video */
    9, 4, 1, 0, 0, 0x0e, 2, 0, 0,             /* interface 1: video */
    9, 4, 2, 0, 0, 0x01, 1, 0, 0,             /* interface 2: audio */
    9, 4, 3, 0, 0, 0x01, 2, 0, 0,             /* interface 3: audio */
    9, 4, 3, 1, 1, 0x01, 2, 0, 0,             /* its alternate setting */
};

static struct usblist_device dev;
static char text[256];

static void test_a_devices_kinds_each_once(void) {
    memset(&dev, 0, sizeof dev);
    usblist_kinds(WEBCAM, sizeof WEBCAM, &dev);
    KTEST_CHECK(dev.kinds == 2u && dev.kind[0] == 0x0e && dev.kind[1] == 0x01);
}

static void test_what_is_not_a_configuration_has_no_kinds(void) {
    uint8_t lying[sizeof WEBCAM];
    memset(&dev, 0, sizeof dev);
    dev.kinds = 5;
    usblist_kinds(WEBCAM, 8, &dev);
    KTEST_CHECK(dev.kinds == 0u);
    usblist_kinds(NULL, 54, &dev);
    KTEST_CHECK(dev.kinds == 0u);
    memcpy(lying, WEBCAM, sizeof lying);
    lying[1] = 4; /* not a configuration */
    usblist_kinds(lying, sizeof lying, &dev);
    KTEST_CHECK(dev.kinds == 0u);
}

static void test_a_chain_that_lies_is_walked_no_further(void) {
    uint8_t lying[sizeof WEBCAM];
    memcpy(lying, WEBCAM, sizeof lying);
    lying[18] = 0; /* the second interface says it is no bytes long */
    usblist_kinds(lying, sizeof lying, &dev);
    KTEST_CHECK(dev.kinds == 1u && dev.kind[0] == 0x0e);
    memcpy(lying, WEBCAM, sizeof lying);
    lying[27] = 200; /* the third runs past the end */
    usblist_kinds(lying, sizeof lying, &dev);
    KTEST_CHECK(dev.kinds == 1u);
    memcpy(lying, WEBCAM, sizeof lying);
    lying[2] = 0xff, lying[3] = 0xff; /* a total past what was read: the bytes given bound it */
    usblist_kinds(lying, sizeof lying, &dev);
    KTEST_CHECK(dev.kinds == 2u);
    usblist_kinds(WEBCAM, 30, &dev); /* only so much was read */
    KTEST_CHECK(dev.kinds == 1u);
}

static void test_more_kinds_than_are_kept(void) {
    uint8_t many[9 + 12 * 9] = {9, 2, 9 + 12 * 9, 0, 12, 1, 0, 0x80, 50};
    for (uint32_t i = 0; i < 12u; i++) {
        uint8_t *at = many + 9u + i * 9u;
        at[0] = 9, at[1] = 4, at[2] = (uint8_t)i, at[5] = (uint8_t)(0x20u + i);
    }
    usblist_kinds(many, sizeof many, &dev);
    KTEST_CHECK(dev.kinds == USBLIST_KINDS && dev.kind[USBLIST_KINDS - 1u] == 0x27);
}

static void test_the_text(void) {
    struct usblist_device d[3] = {
        {.root_port = 1, .speed = 3, .vendor = 0x2109, .product = 0x3431, .device_class = 9},
        {.number = 1, .root_port = 1, .route = 0x1, .speed = 3, .vendor = 0x046d, .product = 0x085c, .device_class = 0xef,
         .kinds = 2, .kind = {0x0e, 0x01}},
        {.number = 5, .root_port = 2, .route = 0x32, .speed = 4, .vendor = 0x0781, .product = 0x5581, .kinds = 1, .kind = {0x08}},
    };
    KTEST_CHECK(usblist_text(d, 3, text, sizeof text) == strlen(text));
    KTEST_CHECK(strcmp(text, "0 port 1 2109:3431 high hub\n"
                             "1 port 1.1 046d:085c high video, audio\n"
                             "5 port 2.2.3 0781:5581 super storage\n") == 0);
    KTEST_CHECK(usblist_text(d, 3, text, 40) == 28u); /* the second line does not fit: left out whole */
    KTEST_CHECK(strcmp(text, "0 port 1 2109:3431 high hub\n") == 0);
    KTEST_CHECK(usblist_text(d, 0, text, sizeof text) == 0u && text[0] == '\0');
    KTEST_CHECK(strcmp(usblist_class_name(0xff), "its maker's own") == 0 && strcmp(usblist_class_name(0x55), "other") == 0);
}

int main(void) {
    KTEST_RUN(test_a_chain_that_lies_is_walked_no_further);
    KTEST_RUN(test_a_devices_kinds_each_once);
    KTEST_RUN(test_more_kinds_than_are_kept);
    KTEST_RUN(test_the_text);
    KTEST_RUN(test_what_is_not_a_configuration_has_no_kinds);
    return ktest_failures();
}
