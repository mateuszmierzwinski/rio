/* USB descriptors and HID reports from an attacker's side (plan E4.5). A
 * device plugged in writes every byte the driver parses (the BadUSB class).
 * The descriptor-walk class is old and recurring: Linux's CVE-2016-2184 (an
 * interface with no endpoints, trusted), CVE-2016-3138 (a missing endpoint),
 * CVE-2017-16529/16531/16532 (bLength and wTotalLength trusted, reads past
 * the buffer), CVE-2020-11669-like descriptor loops. Each case here hands the
 * parser exactly the bytes, in a buffer of exactly that size, so that under
 * ASan a read one past is caught. */
#include "core/hidinput.h"
#include "core/usbdesc.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static int parse_exact(const uint8_t *bytes, uint32_t len, struct usbdesc_config *c) {
    uint8_t *copy = malloc(len == 0u ? 1u : len);
    int rc;
    memcpy(copy, bytes, len);
    rc = usbdesc_parse(copy, len, c);
    free(copy);
    return rc;
}

static const uint8_t keyboard[] = {9, 2, 25, 0, 1, 1, 0, 0xa0, 50, 9, 4, 0, 0, 1, 3, 1, 1, 0,
                                   7, 5, 0x81, 3, 8, 0, 10};

/* Every truncation of a good descriptor: never a read past, never an
 * endpoint taken from a cut one. */
static void test_every_truncation(void) {
    struct usbdesc_config c;
    for (uint32_t len = 0; len <= sizeof keyboard; len++) {
        int rc = parse_exact(keyboard, len, &c);
        KTEST_CHECK(len < 9u ? rc == KERR_INVAL : rc == KERR_OK);
        KTEST_CHECK(c.hid_count == (len == sizeof keyboard ? 1u : 0u));
    }
}

/* bLength 0 and 1 would loop for ever or read the type past the end. */
static void test_lengths_that_do_not_advance(void) {
    uint8_t zero[] = {9, 2, 20, 0, 1, 1, 0, 0xa0, 50, 0, 4, 0, 0, 1, 3, 1, 1, 0, 0, 0};
    uint8_t one[] = {9, 2, 11, 0, 1, 1, 0, 0xa0, 50, 1, 4};
    struct usbdesc_config c;
    KTEST_CHECK(parse_exact(zero, sizeof zero, &c) == KERR_OK && c.hid_count == 0);
    KTEST_CHECK(parse_exact(one, sizeof one, &c) == KERR_OK && c.hid_count == 0);
}

/* A total larger than what arrived, a header longer than the total, and an
 * interface or endpoint shorter than its fields. */
static void test_lengths_that_lie(void) {
    uint8_t big_total[sizeof keyboard], long_header[sizeof keyboard];
    uint8_t short_parts[] = {9, 2, 21, 0, 1, 1, 0, 0xa0, 50, 5, 4, 0, 0, 1, 7, 5, 0x81, 3, 8, 0, 10};
    struct usbdesc_config c;
    memcpy(big_total, keyboard, sizeof keyboard);
    big_total[2] = 0xff, big_total[3] = 0xff;
    KTEST_CHECK(parse_exact(big_total, sizeof big_total, &c) == KERR_OK && c.hid_count == 1);
    memcpy(long_header, keyboard, sizeof keyboard);
    long_header[0] = 200;
    KTEST_CHECK(parse_exact(long_header, sizeof long_header, &c) == KERR_INVAL);
    KTEST_CHECK(parse_exact(short_parts, sizeof short_parts, &c) == KERR_OK && c.hid_count == 0);
}

/* An endpoint of 0 bytes or interval 0, an IN bulk endpoint, endpoint 0, a
 * reserved address bit: none is taken. More boot interfaces than kept: the
 * array is not overrun. */
static void test_endpoints_that_cannot_be_used(void) {
    uint8_t d[9 + 6 * 16];
    struct usbdesc_config c;
    const uint8_t bad[6][7] = {{7, 5, 0x81, 3, 0, 0, 10}, {7, 5, 0x81, 3, 8, 0, 0}, {7, 5, 0x81, 2, 8, 0, 10},
                               {7, 5, 0x80, 3, 8, 0, 10}, {7, 5, 0xf1, 3, 8, 0, 10}, {7, 5, 0x81, 3, 8, 0, 10}};
    memcpy(d, (const uint8_t[]){9, 2, sizeof d, 0, 6, 1, 0, 0xa0, 50}, 9);
    for (uint32_t i = 0; i < 6u; i++) {
        memcpy(d + 9 + i * 16, (const uint8_t[]){9, 4, (uint8_t)i, 0, 1, 3, 1, 2, 0}, 9);
        memcpy(d + 18 + i * 16, bad[i], 7);
    }
    KTEST_CHECK(parse_exact(d, sizeof d, &c) == KERR_OK && c.hid_count == 1 && c.hid[0].interface == 5);
    for (uint32_t i = 0; i < 6u; i++) {
        memcpy(d + 18 + i * 16, bad[5], 7);
    }
    KTEST_CHECK(parse_exact(d, sizeof d, &c) == KERR_OK && c.hid_count == USBDESC_HID_MAX);
}

/* Random descriptors: a fixed seed, so a failure is reproducible. */
static void test_random_bytes(void) {
    struct usbdesc_config c;
    uint8_t d[96];
    srand(4242);
    for (uint32_t round = 0; round < 200000u; round++) {
        uint32_t len = (uint32_t)rand() % sizeof d;
        for (uint32_t i = 0; i < len; i++) {
            d[i] = (uint8_t)rand();
        }
        if (len >= 2u && round % 2u == 0u) {
            d[1] = 2; /* half of them get past the header */
        }
        (void)parse_exact(d, len, &c);
        KTEST_CHECK(c.hid_count <= USBDESC_HID_MAX);
    }
}

/* Reports of any length and content: the queue stays bounded, every record
 * is a pointer or a key, and a key record always has a keysym. */
static void test_reports_of_any_shape(void) {
    static struct hidinput_keyboard kb;
    static struct hidinput_queue q;
    struct hidinput_record r;
    uint8_t rep[64];
    srand(77);
    for (uint32_t round = 0; round < 100000u; round++) {
        uint32_t len = (uint32_t)rand() % sizeof rep;
        for (uint32_t i = 0; i < len; i++) {
            rep[i] = (uint8_t)rand();
        }
        (void)hidinput_keyboard(&kb, 1u, rep, len, &q);
        (void)hidinput_mouse(2u, rep, len, &q);
        KTEST_CHECK(q.count <= HIDINPUT_QUEUE);
    }
    while (hidinput_take(&q, &r)) {
        KTEST_CHECK(r.kind == HIDINPUT_POINTER || (r.kind == HIDINPUT_KEY && r.keysym != 0u));
        KTEST_CHECK(r.buttons <= 7u);
    }
}

int main(void) {
    KTEST_RUN(test_every_truncation);
    KTEST_RUN(test_lengths_that_do_not_advance);
    KTEST_RUN(test_lengths_that_lie);
    KTEST_RUN(test_endpoints_that_cannot_be_used);
    KTEST_RUN(test_random_bytes);
    KTEST_RUN(test_reports_of_any_shape);
    return ktest_failures();
}
