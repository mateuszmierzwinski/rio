/* usbraw: what a program's written request says, and the queue it reads from. */
#include <string.h>

#include "core/errno.h"
#include "core/usbraw.h"
#include "ktest.h"

static void test_a_control_request(void) {
    /* GET_DESCRIPTOR(configuration), 255 bytes, of device 7 */
    static const uint8_t get[] = {1, 7, 0x80, 6, 0x00, 0x02, 0, 0, 0xff, 0x00};
    /* a vendor OUT request with three bytes of data */
    static const uint8_t out[] = {1, 3, 0x40, 0x09, 0x34, 0x12, 0x02, 0x00, 3, 0, 0xaa, 0xbb, 0xcc};
    struct usbraw_control c;
    KTEST_CHECK(usbraw_parse_control(get, sizeof get, &c) == KERR_OK && c.device == 7 && c.type == 0x80 && c.request == 6);
    KTEST_CHECK(c.value == 0x0200 && c.index == 0 && c.length == 255 && c.data == NULL);
    KTEST_CHECK(usbraw_parse_control(out, sizeof out, &c) == KERR_OK && c.value == 0x1234 && c.index == 2 && c.length == 3);
    KTEST_CHECK(c.data == out + 10 && c.data[2] == 0xcc);
}

static void test_requests_that_are_refused(void) {
    static const uint8_t set_address[] = {1, 7, 0x00, 5, 9, 0, 0, 0, 0, 0};
    static const uint8_t vendor_five[] = {1, 7, 0x40, 5, 9, 0, 0, 0, 0, 0};
    static const uint8_t short_out[] = {1, 3, 0x40, 9, 0, 0, 0, 0, 3, 0, 0xaa};
    static const uint8_t in_with_data[] = {1, 7, 0x80, 6, 0, 2, 0, 0, 9, 0, 0xaa};
    static const uint8_t too_long[] = {1, 7, 0x80, 6, 0, 2, 0, 0, 0x01, 0x01};
    static const uint8_t another[] = {2, 7, 0x80, 6, 0, 2, 0, 0, 9, 0};
    struct usbraw_control c;
    KTEST_CHECK(usbraw_parse_control(set_address, sizeof set_address, &c) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_control(vendor_five, sizeof vendor_five, &c) == KERR_OK); /* request 5 of its maker's is not SET_ADDRESS */
    KTEST_CHECK(usbraw_parse_control(short_out, sizeof short_out, &c) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_control(in_with_data, sizeof in_with_data, &c) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_control(too_long, sizeof too_long, &c) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_control(another, sizeof another, &c) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_control(set_address, 9, &c) == KERR_INVAL && usbraw_parse_control(set_address, 0, &c) == KERR_INVAL);
}

static void test_a_listening_request(void) {
    static const uint8_t good[] = {2, 7, 1, 0x81, 32, 0, 4};
    uint8_t bad[sizeof good];
    struct usbraw_listen l;
    KTEST_CHECK(usbraw_parse_listen(good, sizeof good, &l) == KERR_OK && l.device == 7 && l.configuration == 1);
    KTEST_CHECK(l.endpoint == 0x81 && l.packet == 32 && l.interval == 4);
    KTEST_CHECK(usbraw_parse_listen(good, sizeof good - 1, &l) == KERR_INVAL && usbraw_parse_listen(good, 0, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[3] = 0x01; /* an OUT endpoint */
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[3] = 0x80; /* endpoint 0 */
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[3] = 0x91; /* no such endpoint number */
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[4] = 0; /* no packet */
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[4] = 1, bad[5] = 1; /* 257 bytes */
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[6] = 0;
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
    memcpy(bad, good, sizeof bad), bad[0] = 1;
    KTEST_CHECK(usbraw_parse_listen(bad, sizeof bad, &l) == KERR_INVAL);
}

/* A configuration of one interface of class `a` and, when `b` is not 0, one of class `b`. */
static uint32_t a_configuration(uint8_t *out, uint8_t a, uint8_t b) {
    uint32_t n = 9;
    memset(out, 0, 64);
    out[0] = 9, out[1] = 2, out[5] = 1;
    for (uint32_t i = 0; i < (b != 0 ? 2u : 1u); i++) {
        out[n] = 9, out[n + 1] = 4, out[n + 2] = (uint8_t)i, out[n + 5] = i == 0 ? a : b;
        out[n + 9] = 7, out[n + 10] = 5, out[n + 11] = 0x81, out[n + 12] = 3, out[n + 13] = 32, out[n + 15] = 4;
        n += 16;
    }
    out[2] = (uint8_t)n;
    return n;
}

static void test_which_devices_a_program_may_hold(void) {
    uint8_t config[64];
    uint32_t n = a_configuration(config, 0xff, 0);
    KTEST_CHECK(usbraw_may_hold(0xff, NULL, 0)); /* a pad that will not give its configuration */
    KTEST_CHECK(usbraw_may_hold(0, config, n));
    n = a_configuration(config, 0xff, 0xff);
    KTEST_CHECK(usbraw_may_hold(0, config, n));
    n = a_configuration(config, 0xff, 3); /* its maker's own and a keyboard: the keyboard is the kernel's */
    KTEST_CHECK(!usbraw_may_hold(0, config, n));
    n = a_configuration(config, 0x58, 0); /* the first Xbox pad */
    KTEST_CHECK(usbraw_may_hold(0, config, n));
    n = a_configuration(config, 8, 0);
    KTEST_CHECK(!usbraw_may_hold(0, config, n) && !usbraw_may_hold(9, config, n));
    KTEST_CHECK(!usbraw_may_hold(0, NULL, 0) && !usbraw_may_hold(0, config, 8));
    config[0] = 9, config[2] = 9;
    KTEST_CHECK(!usbraw_may_hold(0, config, 9)); /* no interface at all */
}

static void test_the_endpoint_listened_to_when_a_device_comes(void) {
    uint8_t config[64];
    struct usbraw_listen l = {0};
    uint32_t n = a_configuration(config, 0xff, 0);
    KTEST_CHECK(usbraw_first_interrupt_in(config, n, &l));
    KTEST_CHECK(l.configuration == 1 && l.endpoint == 0x81 && l.packet == 32 && l.interval == 4);
    config[9 + 12] = 2; /* a bulk endpoint: nothing to listen to */
    KTEST_CHECK(!usbraw_first_interrupt_in(config, n, &l));
    config[9 + 12] = 3, config[9 + 11] = 0x01; /* an OUT endpoint */
    KTEST_CHECK(!usbraw_first_interrupt_in(config, n, &l));
    config[9 + 11] = 0x81;
    KTEST_CHECK(!usbraw_first_interrupt_in(config, 20, &l)); /* cut before the endpoint */
    KTEST_CHECK(!usbraw_first_interrupt_in(NULL, 0, &l));
}

static void test_the_queue(void) {
    static struct usbraw_queue q;
    static const uint8_t report[20] = {0x00, 0x14, 0x10, 0x00};
    uint8_t out[USBRAW_PACKET_MAX];
    usbraw_queue_begin(&q);
    KTEST_CHECK(usbraw_queue_next(&q) == 0 && usbraw_queue_take(&q, out, sizeof out) == 0);
    KTEST_CHECK(usbraw_queue_put(&q, USBRAW_REPORT, 7, 0x81, report, sizeof report) && usbraw_queue_put(&q, USBRAW_GONE, 7, 0, NULL, 0));
    KTEST_CHECK(q.packets == 2 && usbraw_queue_next(&q) == 23 && usbraw_queue_take(&q, out, 22) == 0 && q.packets == 2);
    KTEST_CHECK(usbraw_queue_take(&q, out, sizeof out) == 23 && out[0] == USBRAW_REPORT && out[1] == 7 && out[2] == 0x81);
    KTEST_CHECK(memcmp(out + 3, report, sizeof report) == 0);
    KTEST_CHECK(usbraw_queue_take(&q, out, sizeof out) == 3 && out[0] == USBRAW_GONE && q.packets == 0 && q.used == 0);
}

/* More reports than there is room for: the oldest go, the newest are read, in order, round the room's end. */
static void test_the_newest_reports_stay(void) {
    static struct usbraw_queue q;
    uint8_t report[20] = {0}, out[USBRAW_PACKET_MAX];
    uint32_t next;
    usbraw_queue_begin(&q);
    for (uint32_t i = 0; i < 1000; i++) {
        report[0] = (uint8_t)i, report[1] = (uint8_t)(i >> 8);
        KTEST_CHECK(usbraw_queue_put(&q, USBRAW_REPORT, 1, 0x81, report, sizeof report));
    }
    KTEST_CHECK(q.packets == USBRAW_QUEUE / 25u && q.lost == 1000u - q.packets && q.used <= USBRAW_QUEUE);
    next = 1000u - q.packets;
    while (usbraw_queue_take(&q, out, sizeof out) == 23) {
        KTEST_CHECK(out[3] == (uint8_t)next && out[4] == (uint8_t)(next >> 8));
        next++;
    }
    KTEST_CHECK(next == 1000 && q.packets == 0);
    KTEST_CHECK(!usbraw_queue_put(&q, USBRAW_REPORT, 1, 0x81, out, USBRAW_DATA_MAX + 1) && q.packets == 0);
    KTEST_CHECK(usbraw_queue_put(&q, USBRAW_REPORT, 1, 0x81, out, USBRAW_DATA_MAX) && usbraw_queue_take(&q, out, sizeof out) == USBRAW_PACKET_MAX);
}

static void test_bulk_requests(void) {
    static const uint8_t open[] = {4, 5, 1, 0x01, 0x81, 0x00, 0x02, 0x00, 0x02};
    static const uint8_t swapped[] = {4, 5, 1, 0x81, 0x01, 0x00, 0x02, 0x00, 0x02};
    static const uint8_t zero_endpoint[] = {4, 5, 1, 0x00, 0x81, 0x00, 0x02, 0x00, 0x02};
    static const uint8_t wide[] = {4, 5, 1, 0x01, 0x81, 0x01, 0x04, 0x00, 0x02};
    static const uint8_t send[] = {5, 5, 0xaa, 0xbb, 0xcc};
    static const uint8_t empty[] = {5, 5};
    static const uint8_t take[] = {6, 5, 0x00, 0x80, 0x00, 0x00};
    static const uint8_t take_none[] = {6, 5, 0, 0, 0, 0};
    static const uint8_t take_much[] = {6, 5, 0x01, 0x80, 0x00, 0x00};
    struct usbraw_bulk_open o;
    struct usbraw_bulk_move m;
    KTEST_CHECK(usbraw_parse_bulk_open(open, sizeof open, &o) == KERR_OK && o.device == 5 && o.configuration == 1);
    KTEST_CHECK(o.out == 0x01 && o.in == 0x81 && o.packet_out == 512 && o.packet_in == 512);
    KTEST_CHECK(usbraw_parse_bulk_open(swapped, sizeof swapped, &o) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_open(zero_endpoint, sizeof zero_endpoint, &o) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_open(wide, sizeof wide, &o) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_open(open, sizeof open - 1, &o) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_out(send, sizeof send, &m) == KERR_OK && m.device == 5 && m.length == 3 && m.data[2] == 0xcc);
    KTEST_CHECK(usbraw_parse_bulk_out(empty, sizeof empty, &m) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_out(send, 2u + USBRAW_BULK_MAX + 1u, &m) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_in(take, sizeof take, &m) == KERR_OK && m.length == USBRAW_BULK_MAX && m.data == NULL);
    KTEST_CHECK(usbraw_parse_bulk_in(take_none, sizeof take_none, &m) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_in(take_much, sizeof take_much, &m) == KERR_INVAL);
    KTEST_CHECK(usbraw_parse_bulk_in(send, sizeof send, &m) == KERR_INVAL);
}

/* A configuration of one interface of class `c` with two bulk endpoints. */
static uint32_t one_interface_of(uint8_t *config, uint8_t c) {
    static const uint8_t made[] = {9, 2, 32, 0, 1, 1, 0, 0x80, 50, 9, 4, 0, 0, 2, 0, 1, 1, 0,
                                   7, 5, 0x01, 2, 0, 2, 0, 7, 5, 0x81, 2, 0, 2, 0};
    memcpy(config, made, sizeof made);
    config[14] = c;
    return sizeof made;
}

static void test_which_devices_may_be_held_in_bulk(void) {
    uint8_t config[64];
    uint32_t n = one_interface_of(config, 6); /* a camera, a phone giving pictures */
    KTEST_CHECK(usbraw_may_hold_in_bulk(0, config, n) && !usbraw_may_hold(0, config, n));
    n = one_interface_of(config, 0xff); /* Android's debugger */
    KTEST_CHECK(usbraw_may_hold_in_bulk(0, config, n));
    n = one_interface_of(config, 8); /* a disk is the kernel's */
    KTEST_CHECK(!usbraw_may_hold_in_bulk(0, config, n));
    n = one_interface_of(config, 0x58); /* a pad is the pad service's */
    KTEST_CHECK(!usbraw_may_hold_in_bulk(0, config, n));
    KTEST_CHECK(!usbraw_may_hold_in_bulk(0, NULL, 0) && usbraw_may_hold_in_bulk(0xff, NULL, 0));
}

static void test_the_interfaces_a_program_opens(void) {
    /* a phone: files (class 6, with an interrupt endpoint between), then the debugger (ff/42/01) */
    static const uint8_t phone[] = {9, 2, 62, 0, 2, 1, 0, 0x80, 250,
                                    9, 4, 0, 0, 3, 6, 1, 1, 0,
                                    7, 5, 0x81, 2, 0x00, 0x02, 0, 7, 5, 0x83, 3, 28, 0, 6, 7, 5, 0x01, 2, 0x00, 0x02, 0,
                                    9, 4, 1, 0, 2, 0xff, 0x42, 1, 0,
                                    7, 5, 0x02, 2, 0x00, 0x04, 0, 7, 5, 0x82, 2, 0x00, 0x04, 0};
    struct usbraw_bulk_interface found[4];
    uint8_t cut[sizeof phone];
    KTEST_CHECK(usbraw_bulk_interfaces(phone, sizeof phone, found, 4) == 2);
    KTEST_CHECK(found[0].number == 0 && found[0].class == 6 && found[0].subclass == 1 && found[0].protocol == 1 && found[0].configuration == 1);
    KTEST_CHECK(found[0].out == 0x01 && found[0].in == 0x81 && found[0].packet_out == 512 && found[0].packet_in == 512);
    KTEST_CHECK(found[1].number == 1 && found[1].class == 0xff && found[1].subclass == 0x42 && found[1].out == 0x02 && found[1].in == 0x82);
    KTEST_CHECK(found[1].packet_in == 1024);
    KTEST_CHECK(usbraw_bulk_interfaces(phone, sizeof phone, found, 1) == 1);
    KTEST_CHECK(usbraw_bulk_interfaces(phone, 8, found, 4) == 0 && usbraw_bulk_interfaces(NULL, 0, found, 4) == 0);
    for (uint32_t n = 9; n < sizeof phone; n++) { /* cut anywhere: fewer interfaces, never a read past the cut */
        memcpy(cut, phone, n);
        KTEST_CHECK(usbraw_bulk_interfaces(cut, n, found, 4) <= 2);
    }
    memcpy(cut, phone, sizeof phone);
    cut[18] = 0; /* a descriptor of length 0 ends the walk */
    KTEST_CHECK(usbraw_bulk_interfaces(cut, sizeof cut, found, 4) == 0);
}

int main(void) {
    KTEST_RUN(test_the_interfaces_a_program_opens);
    KTEST_RUN(test_bulk_requests);
    KTEST_RUN(test_which_devices_may_be_held_in_bulk);
    KTEST_RUN(test_a_control_request);
    KTEST_RUN(test_requests_that_are_refused);
    KTEST_RUN(test_a_listening_request);
    KTEST_RUN(test_which_devices_a_program_may_hold);
    KTEST_RUN(test_the_endpoint_listened_to_when_a_device_comes);
    KTEST_RUN(test_the_queue);
    KTEST_RUN(test_the_newest_reports_stay);
    return ktest_failures();
}
