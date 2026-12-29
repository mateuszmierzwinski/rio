/* usbdesc — see usbdesc.h. */
#include "core/usbdesc.h"

#include <stddef.h>

#include "core/errno.h"

#define DESC_CONFIGURATION 2u
#define DESC_INTERFACE 4u
#define DESC_ENDPOINT 5u
#define CONFIG_BYTES 9u
#define INTERFACE_BYTES 9u
#define ENDPOINT_BYTES 7u
#define CLASS_HID 3u
#define SUBCLASS_BOOT 1u
#define ENDPOINT_IN 0x80u
#define TRANSFER_INTERRUPT 3u

/* The interface being read: whether it is a boot one still wanting its
 * endpoint, and what it is so far. */
struct walk {
    struct usbdesc_config *out;
    struct usbdesc_hid pending;
    bool wanting;
};

static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static bool is_boot_interface(const uint8_t *d) {
    return d[3] == 0u /* bAlternateSetting */ && d[5] == CLASS_HID && d[6] == SUBCLASS_BOOT &&
           (d[7] == USBDESC_KEYBOARD || d[7] == USBDESC_MOUSE);
}

static void take_interface(struct walk *w, const uint8_t *d, uint32_t len) {
    w->wanting = len >= INTERFACE_BYTES && is_boot_interface(d) &&
                 w->out->hid_count < USBDESC_HID_MAX;
    if (w->wanting) {
        w->pending.interface = d[2];
        w->pending.protocol = d[7];
    }
}

/* The interface's first interrupt IN endpoint, if it is usable: a packet and
 * an interval of 0 would make a transfer that never moves or never comes. */
static void take_endpoint(struct walk *w, const uint8_t *d, uint32_t len) {
    uint16_t packet;
    if (!w->wanting || len < ENDPOINT_BYTES || (d[2] & ENDPOINT_IN) == 0 ||
        (d[3] & 3u) != TRANSFER_INTERRUPT) {
        return;
    }
    packet = le16(d + 4) & 0x7ffu;
    w->wanting = false; /* the first IN interrupt endpoint decides, usable or not */
    if (packet == 0u || d[6] == 0u || usbdesc_dci(d[2]) == 0u) {
        return;
    }
    w->pending.endpoint = d[2];
    w->pending.max_packet = packet;
    w->pending.interval = d[6];
    w->out->hid[w->out->hid_count++] = w->pending;
}

static void take(struct walk *w, const uint8_t *d, uint32_t len) {
    if (d[1] == DESC_INTERFACE) {
        take_interface(w, d, len);
    } else if (d[1] == DESC_ENDPOINT) {
        take_endpoint(w, d, len);
    }
}

int usbdesc_parse(const uint8_t *bytes, uint32_t len, struct usbdesc_config *out) {
    struct walk w = {out, {0}, false};
    uint32_t end, at;
    *out = (struct usbdesc_config){0};
    if (bytes == NULL || len < CONFIG_BYTES || bytes[1] != DESC_CONFIGURATION ||
        bytes[0] < CONFIG_BYTES) {
        return KERR_INVAL;
    }
    end = le16(bytes + 2) < len ? le16(bytes + 2) : len;
    if (bytes[0] > end) {
        return KERR_INVAL;
    }
    out->value = bytes[5];
    for (at = bytes[0]; at + 2u <= end;) {
        uint32_t dlen = bytes[at];
        if (dlen < 2u || dlen > end - at) {
            break; /* a chain that does not hold together: keep what was found */
        }
        take(&w, bytes + at, dlen);
        at += dlen;
    }
    return KERR_OK;
}

#define CLASS_STORAGE 8u
#define SUBCLASS_SCSI 6u
#define PROTOCOL_BULK_ONLY 0x50u
#define TRANSFER_BULK 2u
#define DESC_SS_COMPANION 0x30u

/* The storage interface being read: inside it or not, and which endpoint was met last (its
 * companion, if one follows, says that endpoint's burst). */
struct storage_walk {
    struct usbdesc_storage *out;
    bool inside;
    uint8_t *last_burst;
};

static void storage_endpoint(struct storage_walk *w, const uint8_t *d, uint32_t len) {
    uint16_t packet = len >= ENDPOINT_BYTES ? le16(d + 4) & 0x7ffu : 0u;
    w->last_burst = NULL;
    if (!w->inside || packet == 0u || (d[3] & 3u) != TRANSFER_BULK || usbdesc_dci(d[2]) == 0u) {
        return;
    }
    if ((d[2] & ENDPOINT_IN) != 0u && w->out->in == 0u) {
        w->out->in = d[2], w->out->packet_in = packet, w->last_burst = &w->out->burst_in;
    } else if ((d[2] & ENDPOINT_IN) == 0u && w->out->out == 0u) {
        w->out->out = d[2], w->out->packet_out = packet, w->last_burst = &w->out->burst_out;
    }
}

static void storage_take(struct storage_walk *w, const uint8_t *d, uint32_t len) {
    if (d[1] == DESC_INTERFACE) {
        bool whole = w->out->in != 0u && w->out->out != 0u;
        w->last_burst = NULL;
        w->inside = !whole && len >= INTERFACE_BYTES && d[3] == 0u && d[5] == CLASS_STORAGE &&
                    d[6] == SUBCLASS_SCSI && d[7] == PROTOCOL_BULK_ONLY;
        if (w->inside) {
            w->out->interface = d[2], w->out->in = w->out->out = 0u; /* a half-found one before it is forgotten */
        }
    } else if (d[1] == DESC_ENDPOINT) {
        storage_endpoint(w, d, len);
    } else if (d[1] == DESC_SS_COMPANION && len >= 3u && w->last_burst != NULL) {
        *w->last_burst = d[2] > 15u ? 15u : d[2];
        w->last_burst = NULL;
    }
}

int usbdesc_storage(const uint8_t *bytes, uint32_t len, struct usbdesc_storage *out) {
    struct storage_walk w = {out, false, NULL};
    uint32_t end, at;
    *out = (struct usbdesc_storage){0};
    if (bytes == NULL || len < CONFIG_BYTES || bytes[1] != DESC_CONFIGURATION || bytes[0] < CONFIG_BYTES) {
        return KERR_INVAL;
    }
    end = le16(bytes + 2) < len ? le16(bytes + 2) : len;
    if (bytes[0] > end) {
        return KERR_INVAL;
    }
    out->value = bytes[5];
    for (at = bytes[0]; at + 2u <= end; at += bytes[at]) {
        uint32_t dlen = bytes[at];
        if (dlen < 2u || dlen > end - at) {
            break;
        }
        storage_take(&w, bytes + at, dlen);
    }
    return out->in != 0u && out->out != 0u ? KERR_OK : KERR_NOENT;
}

/* floor(log2(v)) for v >= 1. */
static uint8_t log2_floor(uint32_t v) {
    uint8_t n = 0;
    while (v > 1u) {
        v >>= 1;
        n++;
    }
    return n;
}

uint8_t usbdesc_xhci_interval(uint32_t speed, uint8_t b_interval) {
    uint8_t b = b_interval == 0u ? 1u : b_interval;
    if (speed == 1u || speed == 2u) {
        uint8_t v = log2_floor((uint32_t)b * 8u); /* milliseconds as 125 us frames */
        return v < 3u ? 3u : (v > 10u ? 10u : v);
    }
    return b > 16u ? 15u : (uint8_t)(b - 1u);
}

uint32_t usbdesc_dci(uint8_t endpoint_address) {
    uint32_t n = endpoint_address & 0x0fu;
    if (n == 0u || (endpoint_address & 0x70u) != 0u) {
        return 0u;
    }
    return n * 2u + ((endpoint_address & ENDPOINT_IN) != 0u ? 1u : 0u);
}
