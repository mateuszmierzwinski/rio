#include "core/wifiusb.h"

#include <stddef.h>

#define DESC_INTERFACE 4u
#define DESC_ENDPOINT 5u
#define CLASS_OWN 0xffu
#define ENDPOINT_BULK 2u
#define HEAD 5u /* a kept packet's: its length in four bytes, then its kind */

static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

bool wifiusb_known(uint16_t vendor, uint16_t product) {
    return vendor == WIFIUSB_VENDOR && (product == WIFIUSB_PRODUCT_BOOT || product == WIFIUSB_PRODUCT_RUNNING);
}

/* One bulk endpoint of the Wi-Fi interface taken into its place. */
static void take_endpoint(const uint8_t *e, struct wifiusb_endpoints *out) {
    uint16_t packet = (uint16_t)(le16(e + 4) & 0x7ffu);
    if ((e[2] & 0x80u) != 0u) {
        if (out->in == 0u) {
            out->in = e[2], out->packet_in = packet;
        }
    } else if (out->out == 0u) {
        out->out = e[2], out->packet_out = packet;
    } else if (out->messages == 0u) {
        out->messages = e[2], out->packet_messages = packet;
    }
}

bool wifiusb_endpoints(const uint8_t *config, uint32_t len, struct wifiusb_endpoints *out) {
    uint32_t end;
    bool ours = false;
    if (config == NULL || len < 9u || config[0] < 9u) {
        return false;
    }
    *out = (struct wifiusb_endpoints){.value = config[5]};
    end = le16(config + 2) < len ? le16(config + 2) : len;
    for (uint32_t at = config[0]; at + 2u <= end && config[at] >= 2u && config[at] <= end - at; at += config[at]) {
        const uint8_t *d = config + at;
        if (d[1] == DESC_INTERFACE && d[0] >= 9u) {
            if (ours && out->in != 0u && out->out != 0u) {
                break; /* the Wi-Fi interface is read: what follows is another's */
            }
            ours = d[5] == CLASS_OWN;
            out->in = out->out = out->messages = 0;
        } else if (ours && d[1] == DESC_ENDPOINT && d[0] >= 7u && (d[3] & 3u) == ENDPOINT_BULK) {
            take_endpoint(d, out);
        }
    }
    return out->in != 0u && out->out != 0u && out->packet_in != 0u && out->packet_out != 0u;
}

void wifiusb_queue_begin(struct wifiusb_queue *q, uint8_t *bytes, uint32_t room) {
    *q = (struct wifiusb_queue){.bytes = bytes, .room = room};
}

static void put_byte(struct wifiusb_queue *q, uint8_t b) {
    q->bytes[(q->first + q->used) % q->room] = b;
    q->used++;
}

bool wifiusb_queue_put(struct wifiusb_queue *q, uint8_t kind, const uint8_t *data, uint32_t n) {
    if (q->bytes == NULL || n > WIFIUSB_TRANSFER_MAX || q->room - q->used < HEAD + n) {
        q->lost++;
        return false;
    }
    for (uint32_t i = 0; i < 4u; i++) {
        put_byte(q, (uint8_t)((n + 1u) >> (8u * i)));
    }
    put_byte(q, kind);
    for (uint32_t i = 0; i < n; i++) {
        put_byte(q, data[i]);
    }
    q->packets++;
    return true;
}

uint32_t wifiusb_queue_next(const struct wifiusb_queue *q) {
    uint32_t n = 0;
    if (q->packets == 0u) {
        return 0;
    }
    for (uint32_t i = 0; i < 4u; i++) {
        n |= (uint32_t)q->bytes[(q->first + i) % q->room] << (8u * i);
    }
    return n;
}

uint32_t wifiusb_queue_take(struct wifiusb_queue *q, uint8_t *out, uint32_t room) {
    uint32_t n = wifiusb_queue_next(q);
    if (n == 0u || n > room) {
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        out[i] = q->bytes[(q->first + 4u + i) % q->room];
    }
    q->first = (q->first + 4u + n) % q->room;
    q->used -= 4u + n;
    q->packets--;
    return n;
}
