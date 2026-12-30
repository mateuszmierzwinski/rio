/* hcistream: whole HCI packets out of the pieces a host controller hands on. */
#include <string.h>

#include "core/hcistream.h"
#include "ktest.h"

static struct {
    uint32_t count;
    uint8_t kind;
    uint32_t n;
    uint8_t bytes[HCI_DATA_MAX];
} got;

static void keep(void *ctx, uint8_t kind, const uint8_t *bytes, uint32_t n) {
    (void)ctx;
    got.count++, got.kind = kind, got.n = n;
    memcpy(got.bytes, bytes, n);
}

static void none_yet(void) {
    memset(&got, 0, sizeof got);
}

/* Command Complete for a reset: 04 0e 04 01 03 0c 00 without the kind byte. */
static const uint8_t RESET_DONE[] = {0x0e, 0x04, 0x01, 0x03, 0x0c, 0x00};

static void test_an_event_in_one_piece(void) {
    struct hci_stream s;
    hci_stream_begin(&s, HCI_EVENT);
    none_yet();
    hci_stream_feed(&s, RESET_DONE, sizeof RESET_DONE, 16, keep, NULL);
    KTEST_CHECK(got.count == 1 && got.kind == HCI_EVENT && got.n == 6 && memcmp(got.bytes, RESET_DONE, 6) == 0);
    KTEST_CHECK(s.dropped == 0 && s.have == 0);
}

/* An event of 40 bytes through an endpoint of 16: pieces of 16, 16 and 8. */
static void test_an_event_in_pieces(void) {
    struct hci_stream s;
    uint8_t event[40] = {0x3e, 38};
    for (uint32_t i = 2; i < sizeof event; i++) {
        event[i] = (uint8_t)i;
    }
    hci_stream_begin(&s, HCI_EVENT);
    none_yet();
    hci_stream_feed(&s, event, 16, 16, keep, NULL);
    hci_stream_feed(&s, event + 16, 16, 16, keep, NULL);
    KTEST_CHECK(got.count == 0);
    hci_stream_feed(&s, event + 32, 8, 16, keep, NULL);
    KTEST_CHECK(got.count == 1 && got.n == 40 && memcmp(got.bytes, event, 40) == 0 && s.dropped == 0);
}

/* An event exactly as long as the pieces asked for ends with an empty piece. */
static void test_an_event_that_fills_its_pieces(void) {
    struct hci_stream s;
    uint8_t event[16] = {0x0e, 14};
    hci_stream_begin(&s, HCI_EVENT);
    none_yet();
    hci_stream_feed(&s, event, 16, 16, keep, NULL);
    KTEST_CHECK(got.count == 1 && got.n == 16);
    hci_stream_feed(&s, event, 0, 16, keep, NULL);
    hci_stream_feed(&s, RESET_DONE, sizeof RESET_DONE, 16, keep, NULL);
    KTEST_CHECK(got.count == 2 && got.n == 6 && s.dropped == 0);
}

static void test_data(void) {
    struct hci_stream s;
    uint8_t data[4 + 300] = {0x40, 0x20, 300 & 0xff, 300 >> 8};
    hci_stream_begin(&s, HCI_DATA);
    none_yet();
    hci_stream_feed(&s, data, 256, 256, keep, NULL);
    KTEST_CHECK(got.count == 0);
    hci_stream_feed(&s, data + 256, 48, 256, keep, NULL);
    KTEST_CHECK(got.count == 1 && got.kind == HCI_DATA && got.n == 304 && s.dropped == 0);
}

/* A transfer that ends before its packet does is dropped, and the next one is read from its start. */
static void test_a_transfer_cut_short(void) {
    struct hci_stream s;
    static const uint8_t half[] = {0x0e, 0x04, 0x01};
    hci_stream_begin(&s, HCI_EVENT);
    none_yet();
    hci_stream_feed(&s, half, sizeof half, 16, keep, NULL);
    KTEST_CHECK(got.count == 0 && s.dropped == 1 && s.have == 0);
    hci_stream_feed(&s, RESET_DONE, sizeof RESET_DONE, 16, keep, NULL);
    KTEST_CHECK(got.count == 1 && got.n == 6);
}

static void test_the_lengths(void) {
    static const uint8_t command[] = {0x03, 0x0c, 0x00}, data[] = {0x01, 0x00, 0x05, 0x01};
    KTEST_CHECK(hci_packet_length(HCI_COMMAND, command, 3) == 3 && hci_packet_length(HCI_COMMAND, command, 2) == 0);
    KTEST_CHECK(hci_packet_length(HCI_DATA, data, 4) == 4 + 0x105 && hci_packet_length(HCI_DATA, data, 3) == 0);
    KTEST_CHECK(hci_packet_length(HCI_EVENT, RESET_DONE, 6) == 6 && hci_packet_length(HCI_EVENT, RESET_DONE, 1) == 0);
    KTEST_CHECK(hci_packet_length(3, data, 4) == 0 && hci_packet_length(0, data, 4) == 0);
}

/* Packets come out in the order they went in, whole, around the ring's end; a full ring loses the newest. */
static void test_the_queue(void) {
    static struct hci_queue q;
    uint8_t packet[1000], out[1 + HCI_DATA_MAX];
    uint32_t put = 0, taken = 0;
    hci_queue_begin(&q);
    KTEST_CHECK(hci_queue_next(&q) == 0 && hci_queue_take(&q, out, sizeof out) == 0);
    KTEST_CHECK(hci_queue_put(&q, HCI_EVENT, RESET_DONE, sizeof RESET_DONE) && hci_queue_next(&q) == 7);
    KTEST_CHECK(hci_queue_take(&q, out, 6) == 0 && hci_queue_next(&q) == 7); /* too little room: it stays */
    KTEST_CHECK(hci_queue_take(&q, out, sizeof out) == 7 && out[0] == HCI_EVENT && memcmp(out + 1, RESET_DONE, 6) == 0);
    for (uint32_t round = 0; round < 200; round++) { /* 200 KB through a 16 KB ring */
        memset(packet, (int)(put & 0xff), sizeof packet);
        KTEST_CHECK(hci_queue_put(&q, HCI_DATA, packet, 500 + put % 500));
        put++;
        if (round % 3 != 0) {
            continue;
        }
        while (hci_queue_next(&q) != 0) {
            uint32_t n = hci_queue_take(&q, out, sizeof out);
            KTEST_CHECK(n == 1 + 500 + taken % 500 && out[0] == HCI_DATA && out[1] == (taken & 0xff) && out[n - 1] == (taken & 0xff));
            taken++;
        }
    }
    hci_queue_begin(&q);
    while (hci_queue_put(&q, HCI_DATA, packet, sizeof packet)) {
    }
    KTEST_CHECK(q.packets == 16 && q.lost == 1 && !hci_queue_put(&q, HCI_DATA, packet, HCI_DATA_MAX + 1) && q.lost == 2);
    KTEST_CHECK(hci_queue_take(&q, out, sizeof out) == 1001 && hci_queue_put(&q, HCI_DATA, packet, sizeof packet));
}

int main(void) {
    KTEST_RUN(test_an_event_in_one_piece);
    KTEST_RUN(test_an_event_in_pieces);
    KTEST_RUN(test_an_event_that_fills_its_pieces);
    KTEST_RUN(test_data);
    KTEST_RUN(test_a_transfer_cut_short);
    KTEST_RUN(test_the_lengths);
    KTEST_RUN(test_the_queue);
    return ktest_failures();
}
