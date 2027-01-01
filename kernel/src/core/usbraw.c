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
#define ENDPOINT_BULK 2u
#define CLASS_OWN 0xffu
#define CLASS_STILL_IMAGE 6u /* cameras and phones: PTP and MTP */
#define BULK_OPEN_BYTES 9u
#define BULK_HEAD 2u
#define BULK_IN_BYTES 6u
#define CLASS_FIRST_XBOX 0x58u /* the first Xbox pad's interfaces: a class of its maker's, outside the USB ones */

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)le16(p) | ((uint32_t)le16(p + 2) << 16);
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

/* Whether an interface of class `c` is one of the `n` in `classes`. */
static bool class_is_among(uint8_t c, const uint8_t *classes, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        if (classes[i] == c) {
            return true;
        }
    }
    return false;
}

/* Whether a device is its maker's own by its device class, or its configuration has interfaces and
 * each one's class is among `classes`. */
static bool every_interface_is_among(uint8_t device_class, const uint8_t *config, uint32_t len, const uint8_t *classes, uint32_t n) {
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
        if (config[at] < 9u || !class_is_among(config[at + 5u], classes, n)) {
            return false;
        }
        interfaces++;
    }
    return interfaces != 0u;
}

bool usbraw_may_hold(uint8_t device_class, const uint8_t *config, uint32_t len) {
    static const uint8_t pads[] = {CLASS_OWN, CLASS_FIRST_XBOX};
    return every_interface_is_among(device_class, config, len, pads, sizeof pads);
}

bool usbraw_may_hold_in_bulk(uint8_t device_class, const uint8_t *config, uint32_t len) {
    static const uint8_t phones[] = {CLASS_OWN, CLASS_STILL_IMAGE};
    return every_interface_is_among(device_class, config, len, phones, sizeof phones);
}

/* Whether `e` is the address of an endpoint other than 0 in the direction asked. */
static bool is_endpoint(uint8_t e, bool in) {
    return ((e & TYPE_IN) != 0u) == in && (e & 0x0fu) != 0u && (e & 0x70u) == 0u;
}

int usbraw_parse_bulk_open(const uint8_t *bytes, uint32_t n, struct usbraw_bulk_open *out) {
    if (n != BULK_OPEN_BYTES || bytes[0] != USBRAW_BULK_OPEN) {
        return KERR_INVAL;
    }
    *out = (struct usbraw_bulk_open){.device = bytes[1], .configuration = bytes[2], .out = bytes[3], .in = bytes[4],
                                     .packet_out = le16(bytes + 5), .packet_in = le16(bytes + 7)};
    if (!is_endpoint(out->out, false) || !is_endpoint(out->in, true) || out->packet_out == 0u ||
        out->packet_out > USBRAW_BULK_PACKET_MAX || out->packet_in == 0u || out->packet_in > USBRAW_BULK_PACKET_MAX) {
        return KERR_INVAL;
    }
    return KERR_OK;
}

int usbraw_parse_bulk_out(const uint8_t *bytes, uint32_t n, struct usbraw_bulk_move *out) {
    if (n <= BULK_HEAD || n > BULK_HEAD + USBRAW_BULK_MAX || bytes[0] != USBRAW_BULK_OUT) {
        return KERR_INVAL;
    }
    *out = (struct usbraw_bulk_move){.device = bytes[1], .length = n - BULK_HEAD, .data = bytes + BULK_HEAD};
    return KERR_OK;
}

int usbraw_parse_bulk_in(const uint8_t *bytes, uint32_t n, struct usbraw_bulk_move *out) {
    if (n != BULK_IN_BYTES || bytes[0] != USBRAW_BULK_IN) {
        return KERR_INVAL;
    }
    *out = (struct usbraw_bulk_move){.device = bytes[1], .length = le32(bytes + 2), .data = NULL};
    return out->length == 0u || out->length > USBRAW_BULK_MAX ? KERR_INVAL : KERR_OK;
}

/* A bulk endpoint descriptor `e` taken into the interface being read: the first of each direction. */
static void take_bulk_endpoint(struct usbraw_bulk_interface *i, const uint8_t *e) {
    uint16_t packet = (uint16_t)(le16(e + 4) & 0x7ffu);
    if (e[0] < 7u || (e[3] & 3u) != ENDPOINT_BULK || packet == 0u) {
        return;
    }
    if ((e[2] & TYPE_IN) != 0u && i->in == 0u) {
        i->in = e[2], i->packet_in = packet;
    } else if ((e[2] & TYPE_IN) == 0u && i->out == 0u) {
        i->out = e[2], i->packet_out = packet;
    }
}

uint32_t usbraw_bulk_interfaces(const uint8_t *config, uint32_t len, struct usbraw_bulk_interface *out, uint32_t max) {
    struct usbraw_bulk_interface now = {0};
    uint32_t found = 0, end;
    bool reading = false;
    if (config == NULL || len < 9u || config[0] < 9u) {
        return 0;
    }
    end = le16(config + 2) < len ? le16(config + 2) : len;
    for (uint32_t at = config[0]; at + 2u <= end && config[at] >= 2u && config[at] <= end - at && found < max; at += config[at]) {
        const uint8_t *d = config + at;
        if (d[1] == DESC_INTERFACE && d[0] >= 9u) {
            reading = d[3] == 0u; /* its first setting only */
            now = (struct usbraw_bulk_interface){.number = d[2], .class = d[5], .subclass = d[6], .protocol = d[7], .configuration = config[5]};
        } else if (d[1] == DESC_ENDPOINT && reading) {
            take_bulk_endpoint(&now, d);
            if (now.in != 0u && now.out != 0u) {
                out[found++] = now;
                reading = false;
            }
        }
    }
    return found;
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
