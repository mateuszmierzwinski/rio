/* USB configuration descriptors (core/usbdesc.h): QEMU's keyboard and mouse
 * as they send them, a composite keyboard, and the xHCI interval rule. */
#include "core/usbdesc.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

/* QEMU's usb-kbd at high speed: configuration, interface 0 (HID boot
 * keyboard), the HID class descriptor, endpoint 0x81 interrupt, 8 bytes,
 * bInterval 7 (2^6 microframes, 8 ms). */
static const uint8_t qemu_keyboard[34] = {
    9, 2, 34, 0, 1, 1, 0, 0xa0, 50,
    9, 4, 0, 0, 1, 3, 1, 1, 0,
    9, 0x21, 0x11, 0x01, 0, 1, 0x22, 63, 0,
    7, 5, 0x81, 3, 8, 0, 7};

/* A composite keyboard: interface 0 a boot keyboard with an OUT endpoint
 * before its IN one; interface 1 a vendor interface; interface 2 a boot
 * mouse at alternate setting 1 (ignored) then 0. */
static const uint8_t composite[] = {
    9, 2, 80, 0, 3, 2, 0, 0xa0, 50,
    9, 4, 0, 0, 2, 3, 1, 1, 0,
    7, 5, 0x02, 3, 8, 0, 10,
    7, 5, 0x81, 3, 8, 0, 10,
    9, 4, 1, 0, 1, 0xff, 0, 0, 0,
    7, 5, 0x83, 3, 64, 0, 1,
    9, 4, 2, 1, 1, 3, 1, 2, 0,
    7, 5, 0x84, 3, 4, 0, 1,
    9, 4, 2, 0, 1, 3, 1, 2, 0,
    7, 5, 0x85, 3, 4, 0, 10};

static void test_qemus_keyboard(void) {
    struct usbdesc_config c;
    KTEST_CHECK(usbdesc_parse(qemu_keyboard, sizeof qemu_keyboard, &c) == KERR_OK);
    KTEST_CHECK(c.value == 1 && c.hid_count == 1);
    KTEST_CHECK(c.hid[0].interface == 0 && c.hid[0].protocol == USBDESC_KEYBOARD);
    KTEST_CHECK(c.hid[0].endpoint == 0x81 && c.hid[0].max_packet == 8 && c.hid[0].interval == 7);
}

static void test_a_composite_device(void) {
    struct usbdesc_config c;
    KTEST_CHECK(usbdesc_parse(composite, sizeof composite, &c) == KERR_OK && c.value == 2);
    KTEST_CHECK(c.hid_count == 2);
    KTEST_CHECK(c.hid[0].protocol == USBDESC_KEYBOARD && c.hid[0].endpoint == 0x81); /* IN, not the OUT */
    KTEST_CHECK(c.hid[1].protocol == USBDESC_MOUSE && c.hid[1].interface == 2 && c.hid[1].endpoint == 0x85);
}

static void test_not_a_configuration(void) {
    uint8_t device[18] = {18, 1};
    struct usbdesc_config c;
    KTEST_CHECK(usbdesc_parse(device, sizeof device, &c) == KERR_INVAL);
    KTEST_CHECK(usbdesc_parse(qemu_keyboard, 8, &c) == KERR_INVAL);
    KTEST_CHECK(usbdesc_parse(NULL, 34, &c) == KERR_INVAL);
}

/* The total the device states bounds the walk as much as the buffer does. */
static void test_the_stated_total_bounds_it(void) {
    uint8_t copy[sizeof qemu_keyboard];
    struct usbdesc_config c;
    memcpy(copy, qemu_keyboard, sizeof copy);
    copy[2] = 27; /* the endpoint lies past the stated total */
    KTEST_CHECK(usbdesc_parse(copy, sizeof copy, &c) == KERR_OK && c.hid_count == 0);
}

static void test_the_xhci_interval(void) {
    KTEST_CHECK(usbdesc_xhci_interval(3, 7) == 6);   /* high speed: 2^(7-1) microframes */
    KTEST_CHECK(usbdesc_xhci_interval(4, 1) == 0);
    KTEST_CHECK(usbdesc_xhci_interval(3, 200) == 15); /* past the range: the largest */
    KTEST_CHECK(usbdesc_xhci_interval(1, 10) == 6);   /* full speed: 10 ms is 80 frames, 2^6 = 64 */
    KTEST_CHECK(usbdesc_xhci_interval(2, 1) == 3);    /* 1 ms */
    KTEST_CHECK(usbdesc_xhci_interval(2, 255) == 10); /* 2040 frames: the largest */
    KTEST_CHECK(usbdesc_xhci_interval(1, 0) == 3);    /* 0 is taken as 1 */
}

static void test_the_context_index(void) {
    KTEST_CHECK(usbdesc_dci(0x81) == 3 && usbdesc_dci(0x01) == 2 && usbdesc_dci(0x8f) == 31);
    KTEST_CHECK(usbdesc_dci(0x80) == 0 && usbdesc_dci(0x00) == 0 && usbdesc_dci(0x91) == 0);
}

/* A SuperSpeed pen drive: one interface, bulk IN and OUT, each with its companion. */
static const uint8_t PEN_DRIVE[] = {
    9, 2, 44, 0, 1, 1, 0, 0x80, 112,
    9, 4, 0, 0, 2, 8, 6, 0x50, 0,
    7, 5, 0x81, 2, 0x00, 0x04, 0,  6, 0x30, 15, 0, 0, 0,
    7, 5, 0x02, 2, 0x00, 0x04, 0,  6, 0x30, 4, 0, 0, 0,
};

/* A Bluetooth dongle as they come: the controller's interface with its three
 * endpoints, then the sound interface (alternate 0 has endpoints of no bytes). */
static const uint8_t DONGLE[] = {
    9, 2, 55, 0, 2, 1, 0, 0xe0, 250,
    9, 4, 0, 0, 3, 0xe0, 1, 1, 0,
    7, 5, 0x81, 3, 16, 0, 1,
    7, 5, 0x02, 2, 64, 0, 0,
    7, 5, 0x82, 2, 64, 0, 0,
    9, 4, 1, 0, 2, 0xe0, 1, 1, 0,
    7, 5, 0x03, 1, 0, 0, 1,
    7, 5, 0x83, 1, 0, 0, 1,
};

static void test_a_bluetooth_dongle(void) {
    struct usbdesc_bluetooth b;
    uint8_t other[sizeof DONGLE];
    KTEST_CHECK(usbdesc_bluetooth(DONGLE, sizeof DONGLE, &b) == KERR_OK);
    KTEST_CHECK(b.value == 1 && b.interface == 0 && b.events == 0x81 && b.in == 0x82 && b.out == 0x02);
    KTEST_CHECK(b.packet_events == 16 && b.packet_in == 64 && b.packet_out == 64 && b.events_interval == 1);
    KTEST_CHECK(usbdesc_bluetooth(PEN_DRIVE, sizeof PEN_DRIVE, &b) == KERR_NOENT && b.events == 0);
    KTEST_CHECK(usbdesc_bluetooth(DONGLE, 32, &b) == KERR_NOENT); /* cut before its bulk IN endpoint */
    KTEST_CHECK(usbdesc_bluetooth(DONGLE, 8, &b) == KERR_INVAL && usbdesc_bluetooth(NULL, 55, &b) == KERR_INVAL);
    memcpy(other, DONGLE, sizeof other);
    other[16] = 2; /* a vendor's own protocol, not the specification's */
    KTEST_CHECK(usbdesc_bluetooth(other, sizeof other, &b) == KERR_NOENT);
    memcpy(other, DONGLE, sizeof other);
    other[24] = 0; /* the events endpoint says it is never asked */
    KTEST_CHECK(usbdesc_bluetooth(other, sizeof other, &b) == KERR_NOENT);
    memcpy(other, DONGLE, sizeof other);
    other[12] = 1; /* alternate setting 1 of the first interface: not looked at; the second has no endpoints with bytes */
    KTEST_CHECK(usbdesc_bluetooth(other, sizeof other, &b) == KERR_NOENT);
}

static void test_a_pen_drive(void) {
    struct usbdesc_storage s;
    uint8_t other[sizeof PEN_DRIVE];
    KTEST_CHECK(usbdesc_storage(PEN_DRIVE, sizeof PEN_DRIVE, &s) == KERR_OK);
    KTEST_CHECK(s.value == 1 && s.interface == 0 && s.in == 0x81 && s.out == 0x02);
    KTEST_CHECK(s.packet_in == 1024 && s.packet_out == 1024 && s.burst_in == 15 && s.burst_out == 4);
    memcpy(other, PEN_DRIVE, sizeof other);
    other[16] = 0x62; /* not the Bulk-Only Transport */
    KTEST_CHECK(usbdesc_storage(other, sizeof other, &s) == KERR_NOENT);
    KTEST_CHECK(usbdesc_storage(PEN_DRIVE, 31, &s) == KERR_NOENT); /* cut before its second endpoint */
    KTEST_CHECK(usbdesc_storage(PEN_DRIVE, 8, &s) == KERR_INVAL && usbdesc_storage(NULL, 44, &s) == KERR_INVAL);
    memcpy(other, PEN_DRIVE, sizeof other);
    other[18] = 0; /* its first endpoint says it is no bytes long */
    KTEST_CHECK(usbdesc_storage(other, sizeof other, &s) == KERR_NOENT);
    memcpy(other, PEN_DRIVE, sizeof other);
    other[21] = 3; /* an interrupt endpoint where the bulk IN should be */
    KTEST_CHECK(usbdesc_storage(other, sizeof other, &s) == KERR_NOENT);
}

int main(void) {
    KTEST_RUN(test_a_pen_drive);
    KTEST_RUN(test_a_bluetooth_dongle);
    KTEST_RUN(test_qemus_keyboard);
    KTEST_RUN(test_a_composite_device);
    KTEST_RUN(test_not_a_configuration);
    KTEST_RUN(test_the_stated_total_bounds_it);
    KTEST_RUN(test_the_xhci_interval);
    KTEST_RUN(test_the_context_index);
    return ktest_failures();
}
