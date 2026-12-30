#include "core/hcistream.h"

#include <stddef.h>

void hci_stream_begin(struct hci_stream *s, uint8_t kind) {
    s->kind = kind;
    s->skipping = false;
    s->have = 0;
    s->dropped = 0;
}

uint32_t hci_packet_length(uint8_t kind, const uint8_t *bytes, uint32_t n) {
    if (kind == HCI_EVENT) {
        return n >= 2u ? 2u + bytes[1] : 0u;
    }
    if (kind == HCI_COMMAND) {
        return n >= 3u ? 3u + bytes[2] : 0u;
    }
    if (kind == HCI_DATA) {
        return n >= 4u ? 4u + ((uint32_t)bytes[2] | (uint32_t)bytes[3] << 8) : 0u;
    }
    return 0u;
}

static uint32_t most_of(const struct hci_stream *s) {
    return s->kind == HCI_EVENT ? HCI_EVENT_MAX : HCI_DATA_MAX;
}

/* The transfer in hand is no packet: counted, and what is left of it let go by. */
static void drop_the_transfer(struct hci_stream *s) {
    s->dropped++;
    s->have = 0;
    s->skipping = true;
}

/* One byte more of the packet; the packet handed on when that was its last. */
static void take_a_byte(struct hci_stream *s, uint8_t b, hci_packet_fn fn, void *ctx) {
    uint32_t whole;
    s->bytes[s->have++] = b;
    whole = hci_packet_length(s->kind, s->bytes, s->have);
    if (whole > most_of(s)) {
        drop_the_transfer(s);
    } else if (whole != 0u && s->have == whole) {
        fn(ctx, s->kind, s->bytes, whole);
        s->have = 0;
    }
}

void hci_stream_feed(struct hci_stream *s, const uint8_t *piece, uint32_t n, uint32_t asked, hci_packet_fn fn, void *ctx) {
    for (uint32_t i = 0; piece != NULL && i < n && !s->skipping; i++) {
        take_a_byte(s, piece[i], fn, ctx);
    }
    if (n >= asked) {
        return; /* the transfer goes on in the next piece */
    }
    if (s->have != 0u) {
        s->dropped++; /* it ended before its packet did */
    }
    s->have = 0;
    s->skipping = false;
}

#define RECORD_HEAD 3u /* a kept packet's kind and its length, low byte first */

void hci_queue_begin(struct hci_queue *q) {
    q->head = q->used = q->packets = q->lost = 0;
}

static uint8_t *queue_at(struct hci_queue *q, uint32_t offset) {
    return &q->bytes[(q->head + offset) % HCI_QUEUE_BYTES];
}

bool hci_queue_put(struct hci_queue *q, uint8_t kind, const uint8_t *bytes, uint32_t n) {
    uint32_t at = q->used;
    if (n > HCI_DATA_MAX || RECORD_HEAD + n > HCI_QUEUE_BYTES - q->used) {
        q->lost++;
        return false;
    }
    *queue_at(q, at) = kind, *queue_at(q, at + 1u) = (uint8_t)n, *queue_at(q, at + 2u) = (uint8_t)(n >> 8);
    for (uint32_t i = 0; i < n; i++) {
        *queue_at(q, at + RECORD_HEAD + i) = bytes[i];
    }
    q->used += RECORD_HEAD + n;
    q->packets++;
    return true;
}

static uint32_t oldest_length(const struct hci_queue *q) {
    return (uint32_t)q->bytes[(q->head + 1u) % HCI_QUEUE_BYTES] | (uint32_t)q->bytes[(q->head + 2u) % HCI_QUEUE_BYTES] << 8;
}

uint32_t hci_queue_next(const struct hci_queue *q) {
    return q->packets != 0u ? 1u + oldest_length(q) : 0u;
}

uint32_t hci_queue_take(struct hci_queue *q, uint8_t *out, uint32_t room) {
    uint32_t n = hci_queue_next(q);
    if (n == 0u || n > room) {
        return 0u;
    }
    out[0] = *queue_at(q, 0);
    for (uint32_t i = 1; i < n; i++) {
        out[i] = *queue_at(q, RECORD_HEAD + i - 1u);
    }
    q->head = (q->head + RECORD_HEAD + n - 1u) % HCI_QUEUE_BYTES;
    q->used -= RECORD_HEAD + n - 1u;
    q->packets--;
    return n;
}
