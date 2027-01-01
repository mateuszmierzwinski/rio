#include "core/usbraw.h"

#include <stddef.h>

#include "core/errno.h"

#define CONTROL_HEAD 10u
#define LISTEN_BYTES 7u
#define TYPE_IN 0x80u
#define TYPE_KIND 0x60u /* bits 5-6 of bmRequestType: 0 is a standard request */
#define SET_ADDRESS 5u
#define DESC_INTERFACE 4u
#define DESC_ENDPOINT 5u
#define ENDPOINT_INTERRUPT 3u
#define CLASS_OWN 0xffu
#define CLASS_FIRST_XBOX 0x58u /* the first Xbox pad's interfaces: a class of its maker's, outside the USB ones */

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

int usbraw_parse_control(const uint8_t *bytes, uint32_t n, struct usbraw_control *out) {
    bool in;
    if (n < CONTROL_HEAD || bytes[0] != USBRAW_CONTROL) {
        return KERR_INVAL;
    }
    *out = (struct usbraw_control){bytes[1], bytes[2], bytes[3], le16(bytes + 4), le16(bytes + 6), le16(bytes + 8), NULL};
    in = (out->type & TYPE_IN) != 0u;
    if (out->length > USBRAW_DATA_MAX || n != CONTROL_HEAD + (in ? 0u : out->length)) {
        return KERR_INVAL;
    }
    if ((out->type & TYPE_KIND) == 0u && out->request == SET_ADDRESS) {
        return KERR_INVAL;
    }
    out->data = !in && out->length != 0u ? bytes + CONTROL_HEAD : NULL;
    return KERR_OK;
}

int usbraw_parse_listen(const uint8_t *bytes, uint32_t n, struct usbraw_listen *out) {
    if (n != LISTEN_BYTES || bytes[0] != USBRAW_LISTEN) {
        return KERR_INVAL;
    }
    *out = (struct usbraw_listen){.device = bytes[1], .configuration = bytes[2], .endpoint = bytes[3],
                                  .interval = bytes[6], .packet = le16(bytes + 4)};
    if ((out->endpoint & TYPE_IN) == 0u || (out->endpoint & 0x0fu) == 0u || (out->endpoint & 0x70u) != 0u ||
        out->packet == 0u || out->packet > USBRAW_DATA_MAX || out->interval == 0u) {
        return KERR_INVAL;
    }
    return KERR_OK;
}

bool usbraw_may_hold(uint8_t device_class, const uint8_t *config, uint32_t len) {
    uint32_t interfaces = 0, end;
    if (device_class == CLASS_OWN) {
        return true;
    }
    if (config == NULL || len < 9u || config[0] < 9u) {
        return false;
    }
    end = le16(config + 2) < len ? le16(config + 2) : len;
    for (uint32_t at = config[0]; at + 2u <= end && config[at] >= 2u && config[at] <= end - at; at += config[at]) {
        if (config[at + 1u] != DESC_INTERFACE) {
            continue;
        }
        if (config[at] < 9u || (config[at + 5u] != CLASS_OWN && config[at + 5u] != CLASS_FIRST_XBOX)) {
            return false;
        }
        interfaces++;
    }
    return interfaces != 0u;
}

bool usbraw_first_interrupt_in(const uint8_t *config, uint32_t len, struct usbraw_listen *out) {
    uint32_t end;
    if (config == NULL || len < 9u || config[0] < 9u) {
        return false;
    }
    end = le16(config + 2) < len ? le16(config + 2) : len;
    for (uint32_t at = config[0]; at + 2u <= end && config[at] >= 2u && config[at] <= end - at; at += config[at]) {
        const uint8_t *e = config + at;
        if (e[1] != DESC_ENDPOINT || e[0] < 7u || (e[2] & TYPE_IN) == 0u || (e[3] & 3u) != ENDPOINT_INTERRUPT) {
            continue;
        }
        *out = (struct usbraw_listen){.configuration = config[5], .endpoint = e[2], .interval = e[6],
                                      .packet = (uint16_t)(le16(e + 4) & 0x7ffu)};
        return out->packet != 0u && out->packet <= USBRAW_DATA_MAX && out->interval != 0u;
    }
    return false;
}

/* ── the queue: each packet behind two bytes of its length, round the room ─ */

void usbraw_queue_begin(struct usbraw_queue *q) {
    q->first = q->used = q->packets = 0;
    q->lost = 0;
}

static uint8_t *at(struct usbraw_queue *q, uint32_t offset) {
    return &q->bytes[(q->first + offset) % USBRAW_QUEUE];
}

uint32_t usbraw_queue_next(const struct usbraw_queue *q) {
    if (q->packets == 0u) {
        return 0;
    }
    return (uint32_t)q->bytes[q->first % USBRAW_QUEUE] | ((uint32_t)q->bytes[(q->first + 1u) % USBRAW_QUEUE] << 8);
}

/* The oldest packet dropped. */
static void drop_the_oldest(struct usbraw_queue *q) {
    uint32_t whole = 2u + usbraw_queue_next(q);
    q->first = (q->first + whole) % USBRAW_QUEUE;
    q->used -= whole;
    q->packets--;
}

bool usbraw_queue_put(struct usbraw_queue *q, uint8_t kind, uint8_t device, uint8_t third, const uint8_t *data, uint32_t n) {
    const uint8_t head[2u + USBRAW_HEAD] = {(uint8_t)(USBRAW_HEAD + n), (uint8_t)((USBRAW_HEAD + n) >> 8), kind, device, third};
    if (n > USBRAW_DATA_MAX) {
        return false;
    }
    while (q->packets != 0u && q->used + sizeof head + n > USBRAW_QUEUE) {
        drop_the_oldest(q);
        q->lost++;
    }
    for (uint32_t i = 0; i < sizeof head; i++) {
        *at(q, q->used + i) = head[i];
    }
    for (uint32_t i = 0; i < n; i++) {
        *at(q, q->used + (uint32_t)sizeof head + i) = data[i];
    }
    q->used += (uint32_t)sizeof head + n;
    q->packets++;
    return true;
}

uint32_t usbraw_queue_take(struct usbraw_queue *q, uint8_t *out, uint32_t room) {
    uint32_t n = usbraw_queue_next(q);
    if (n == 0u || n > room) {
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        out[i] = *at(q, 2u + i);
    }
    drop_the_oldest(q);
    return n;
}
