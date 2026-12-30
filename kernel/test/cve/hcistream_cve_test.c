/* hcistream against a hostile dongle (Rule 25): the class is the one behind
 * BlueZ's and Linux's HCI reassembly overflows (CVE-2017-1000251's family,
 * and hci_event length trust such as CVE-2019-3459/3460 at the layer
 * above): a controller's stated length believed. Here the dongle says
 * whatever it likes and nothing may be written past the stream's buffer. */
#include <string.h>

#include "core/hcistream.h"
#include "ktest.h"

static uint32_t packets, longest;

static void count(void *ctx, uint8_t kind, const uint8_t *bytes, uint32_t n) {
    (void)ctx, (void)kind, (void)bytes;
    packets++;
    longest = n > longest ? n : longest;
}

/* The stream between two guards: a write past its buffer would break the second. */
struct guarded {
    uint8_t before[64];
    struct hci_stream s;
    uint8_t after[64];
};

static bool guards_whole(const struct guarded *g) {
    for (uint32_t i = 0; i < 64; i++) {
        if (g->before[i] != 0xa5 || g->after[i] != 0xa5) {
            return false;
        }
    }
    return true;
}

static void guarded_begin(struct guarded *g, uint8_t kind) {
    memset(g, 0xa5, sizeof *g);
    hci_stream_begin(&g->s, kind);
    packets = longest = 0;
}

/* A data packet that says it is 65535 bytes long, followed by as many: dropped, never stored. */
static void test_a_length_that_lies(void) {
    static struct guarded g;
    uint8_t piece[256];
    guarded_begin(&g, HCI_DATA);
    memset(piece, 0xff, sizeof piece);
    for (uint32_t i = 0; i < 300; i++) {
        hci_stream_feed(&g.s, piece, sizeof piece, sizeof piece, count, NULL);
    }
    KTEST_CHECK(packets == 0 && g.s.dropped == 1 && guards_whole(&g));
    piece[0] = 0x01, piece[1] = 0x00, piece[2] = 0x02, piece[3] = 0x00; /* the next transfer is read again */
    hci_stream_feed(&g.s, piece, 0, sizeof piece, count, NULL);
    hci_stream_feed(&g.s, piece, 6, sizeof piece, count, NULL);
    KTEST_CHECK(packets == 1 && longest == 6 && guards_whole(&g));
}

/* The longest packets that are allowed fit exactly. */
static void test_the_longest_allowed(void) {
    static struct guarded g;
    static uint8_t data[HCI_DATA_MAX + 3];
    uint8_t event[HCI_EVENT_MAX];
    guarded_begin(&g, HCI_DATA);
    data[2] = 1021 & 0xff, data[3] = 1021 >> 8;
    hci_stream_feed(&g.s, data, HCI_DATA_MAX, 4096, count, NULL);
    KTEST_CHECK(packets == 1 && longest == HCI_DATA_MAX && guards_whole(&g));
    data[2] = 1022 & 0xff; /* one more than a controller may send */
    hci_stream_feed(&g.s, data, HCI_DATA_MAX + 1, 4096, count, NULL);
    KTEST_CHECK(packets == 1 && g.s.dropped == 1 && guards_whole(&g));
    guarded_begin(&g, HCI_EVENT);
    memset(event, 0xff, sizeof event);
    hci_stream_feed(&g.s, event, sizeof event, 4096, count, NULL);
    KTEST_CHECK(packets == 1 && longest == HCI_EVENT_MAX && guards_whole(&g));
}

/* Every piece length and every byte value, endlessly: no state it can be left in writes outside. */
static void test_noise(void) {
    static struct guarded g;
    uint8_t piece[64];
    uint32_t seed = 12345;
    guarded_begin(&g, HCI_EVENT);
    for (uint32_t round = 0; round < 20000; round++) {
        uint32_t n;
        for (uint32_t i = 0; i < sizeof piece; i++) {
            seed = seed * 1664525u + 1013904223u;
            piece[i] = (uint8_t)(seed >> 24);
        }
        n = (seed >> 8) % (sizeof piece + 1u);
        hci_stream_feed(&g.s, piece, n, round % 3u == 0 ? 16u : 64u, count, NULL);
        if (round == 10000) {
            g.s.kind = HCI_DATA;
        }
    }
    KTEST_CHECK(guards_whole(&g) && longest <= HCI_DATA_MAX && g.s.have <= HCI_DATA_MAX);
    hci_stream_feed(&g.s, NULL, 5, 16, count, NULL); /* no bytes at all */
    KTEST_CHECK(guards_whole(&g));
}

int main(void) {
    KTEST_RUN(test_a_length_that_lies);
    KTEST_RUN(test_the_longest_allowed);
    KTEST_RUN(test_noise);
    return ktest_failures();
}
