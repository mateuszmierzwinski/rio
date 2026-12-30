/* hcistream — whole HCI packets out of what a Bluetooth controller's USB
 * endpoints bring (plan K10.5).
 *
 * Over USB a controller sends an event on its interrupt endpoint and a data
 * packet on its bulk one, each as one transfer (Bluetooth Core, Vol 4 Part
 * B). The host controller hands a transfer on in pieces: as many bytes as
 * were asked for at a time, and a shorter piece (or an empty one) last. This
 * puts the pieces together again by the packet's own header: an event says
 * its length in its second byte, a data packet in its third and fourth.
 *
 * Every byte is the dongle's, and a dongle can be anything plugged in, so
 * the reading is total: a packet that says it is longer than one can be is
 * dropped to the end of its transfer, a transfer that ends before its packet
 * does is dropped, and nothing is ever written past the buffer
 * (test/cve/hcistream_cve_test.c). Pure. */
#ifndef MINIKERN_CORE_HCISTREAM_H
#define MINIKERN_CORE_HCISTREAM_H

#include <stdbool.h>
#include <stdint.h>

/* The packet kinds, by the numbers the UART transport gives them (Vol 4
 * Part A), which /dev/bluetooth uses as each packet's first byte. */
#define HCI_COMMAND 1u
#define HCI_DATA 2u
#define HCI_EVENT 4u

#define HCI_EVENT_MAX (2u + 255u)   /* an event's header and the most its length byte can say */
#define HCI_DATA_MAX (4u + 1021u)   /* a data packet's header and the largest a controller gives (three slots' worth) */

struct hci_stream {
    uint8_t kind;      /* HCI_EVENT or HCI_DATA */
    bool skipping;     /* what is left of this transfer is not a packet: let go by */
    uint16_t have;     /* bytes of the packet so far */
    uint32_t dropped;  /* transfers that were not a packet */
    uint8_t bytes[HCI_DATA_MAX];
};

/* A whole packet: `n` bytes of kind `kind`, valid for the call only. */
typedef void (*hci_packet_fn)(void *ctx, uint8_t kind, const uint8_t *bytes, uint32_t n);

/* A stream of events or of data, empty. */
void hci_stream_begin(struct hci_stream *s, uint8_t kind);

/* One piece of a transfer: `n` bytes, where the host controller asked for
 * `asked` (a piece shorter than that ends its transfer). Each packet the
 * piece completes is handed to `fn`. */
void hci_stream_feed(struct hci_stream *s, const uint8_t *piece, uint32_t n, uint32_t asked, hci_packet_fn fn, void *ctx);

/* **Packets kept until a program reads them**: a ring of bytes, each packet
 * led by its kind and its length. A packet there is no room for is counted
 * and not kept (a program that does not read loses the newest, never the
 * order of what it has). */
#define HCI_QUEUE_BYTES 16384u

struct hci_queue {
    uint32_t head, used; /* where the oldest packet begins, and the bytes in use */
    uint32_t packets, lost;
    uint8_t bytes[HCI_QUEUE_BYTES];
};

void hci_queue_begin(struct hci_queue *q);

/* False, and counted, when there is no room or the packet is longer than one can be. */
bool hci_queue_put(struct hci_queue *q, uint8_t kind, const uint8_t *bytes, uint32_t n);

/* How long the oldest packet is as a program reads it (its kind byte, then
 * the packet); 0 when there is none. */
uint32_t hci_queue_next(const struct hci_queue *q);

/* The oldest packet into `out` (`room` at least `hci_queue_next`), its kind
 * first: its length, or 0 when there is none or it does not fit (it stays). */
uint32_t hci_queue_take(struct hci_queue *q, uint8_t *out, uint32_t room);

/* How long a command, a data packet or an event of `n` bytes says it is by
 * its header (the whole packet, header included), or 0 when `n` bytes do
 * not hold the header or `kind` is none of the three. */
uint32_t hci_packet_length(uint8_t kind, const uint8_t *bytes, uint32_t n);

#endif
