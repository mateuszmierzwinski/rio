#include "core/wififrame.h"

#include <stddef.h>

#include "core/bytes.h"

#define TYPE_DATA 0x01u
#define TYPE_NOT_DATA 0x10u /* set in a unit's type: a message of some kind */
#define QUEUE_BEST_EFFORT 1u
#define NO_TID 0xffu
#define IN_HEAD 60u
#define IN_FLAGS 48u
#define IN_UPLOAD (1u << 6)
#define IN_MANAGEMENT (1u << 1) /* the frame is a management frame, whole */
#define FRAME_HEAD 24u
#define TYPE_MASK 0x0cu
#define TYPE_IS_DATA 0x08u
#define SUBTYPE_QOS 0x80u
#define SUBTYPE_NO_DATA 0x40u
#define TO_DS 0x01u
#define FROM_DS 0x02u
#define PROTECTED 0x40u
#define ORDER 0x80u
#define QOS_AMSDU 0x80u
#define CIPHER_HEAD 8u
#define SNAP 8u
#define ETH_HEAD 14u
#define USB_PACKET 512u

static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

uint32_t wififrame_out(const struct wififrame_link *l, const uint8_t *eth, uint32_t len, uint8_t *out, uint32_t room) {
    uint32_t payload = len - ETH_HEAD, total = WIFIFRAME_OUT_HEAD + payload;
    uint8_t *d = out + 4;
    if (len < ETH_HEAD || len > WIFIFRAME_ETH_MAX || total + 1u > room) {
        return 0;
    }
    memset(out, 0, WIFIFRAME_OUT_HEAD);
    out[0] = (uint8_t)total, out[1] = (uint8_t)((total >> 8) & 0x0fu), out[2] = TYPE_DATA;
    d[0] = (uint8_t)payload, d[1] = (uint8_t)(payload >> 8);
    memcpy(d + 8, eth, 6);       /* to */
    memcpy(d + 14, eth + 6, 6);  /* from */
    d[20] = eth[12], d[21] = eth[13];
    d[22] = QUEUE_BEST_EFFORT, d[23] = l->qos ? 0u : NO_TID;
    d[24] = l->interface, d[25] = l->station;
    memcpy(out + WIFIFRAME_OUT_HEAD, eth + ETH_HEAD, payload);
    if (total % USB_PACKET == 0u) {
        out[total++] = 0;
    }
    return total;
}

/* One Ethernet frame: to, from, and from `type_on` its EtherType and payload. */
static void hand_on(const uint8_t *to, const uint8_t *from, const uint8_t *type_on, uint32_t n, uint8_t *scratch,
                    wififrame_fn fn, void *ctx) {
    if (n < 2u || n > WIFIFRAME_ETH_MAX - 12u) {
        return;
    }
    memcpy(scratch, to, 6);
    memcpy(scratch + 6, from, 6);
    memcpy(scratch + 12, type_on, n);
    fn(ctx, scratch, 12u + n);
}

static bool has_snap(const uint8_t *p) {
    return p[0] == 0xaau && p[1] == 0xaau && p[2] == 0x03u && p[3] == 0u && p[4] == 0u && p[5] == 0u;
}

/* The frames in one that carries several: each its own addresses, its
 * length, a SNAP head and its payload, padded to four bytes but the last. */
static void each_in_the_bundle(const uint8_t *b, uint32_t n, uint8_t *scratch, wififrame_fn fn, void *ctx) {
    while (n >= ETH_HEAD + SNAP) {
        uint32_t inner = ((uint32_t)b[12] << 8) | b[13], whole = ETH_HEAD + inner;
        if (inner < SNAP || whole > n || !has_snap(b + ETH_HEAD)) {
            return;
        }
        hand_on(b, b + 6, b + ETH_HEAD + 6u, inner - 6u, scratch, fn, ctx);
        whole = (whole + 3u) & ~3u;
        if (whole >= n) {
            return;
        }
        b += whole, n -= whole;
    }
}

/* Where an 802.11 data frame's body starts (past its head, its QoS and
 * control fields and the cipher's head); 0 for one cut short. `bundle` says
 * whether the body is several frames. */
static uint32_t body_of(const uint8_t *f, uint32_t n, bool *bundle) {
    uint32_t at = FRAME_HEAD;
    *bundle = false;
    if ((f[0] & SUBTYPE_QOS) != 0u) {
        if (n < FRAME_HEAD + 2u) {
            return 0;
        }
        *bundle = (f[FRAME_HEAD] & QOS_AMSDU) != 0u;
        at += 2u + ((f[1] & ORDER) != 0u ? 4u : 0u);
    }
    at += (f[1] & PROTECTED) != 0u ? CIPHER_HEAD : 0u;
    return at + SNAP <= n ? at : 0u;
}

/* A transfer from the firmware read for frames going `way` (FROM_DS: from
 * an access point to this station; TO_DS: from a station to this access point). */
static enum wififrame_kind frames_in(const uint8_t *transfer, uint32_t len, uint8_t way, uint8_t *scratch, wififrame_fn fn,
                                     void *ctx) {
    const uint8_t *f = transfer + IN_HEAD;
    uint32_t n, at;
    bool bundle;
    if (transfer == NULL || len < 4u || (transfer[2] & TYPE_NOT_DATA) != 0u) {
        return WIFIFRAME_MESSAGE;
    }
    if (len < IN_HEAD + FRAME_HEAD || (transfer[IN_FLAGS] & IN_UPLOAD) == 0u) {
        return WIFIFRAME_NOTHING;
    }
    n = le16(transfer) >= FRAME_HEAD && le16(transfer) <= len - IN_HEAD ? le16(transfer) : len - IN_HEAD;
    if ((f[0] & TYPE_MASK) != TYPE_IS_DATA || (f[0] & SUBTYPE_NO_DATA) != 0u || (f[1] & (TO_DS | FROM_DS)) != way) {
        return WIFIFRAME_NOTHING;
    }
    at = body_of(f, n, &bundle);
    if (at == 0u) {
        return WIFIFRAME_NOTHING;
    }
    if (bundle && !(has_snap(f + at) && f[at + 6u] > 0x06u)) { /* some firmware marks a single frame as a bundle */
        each_in_the_bundle(f + at, n - at, scratch, fn, ctx);
        return WIFIFRAME_TRAFFIC;
    }
    if (!has_snap(f + at)) {
        return WIFIFRAME_NOTHING;
    }
    if ((((uint32_t)f[at + 6u] << 8) | f[at + 7u]) == WIFIFRAME_ETHERTYPE_EAPOL) {
        return WIFIFRAME_HANDSHAKE;
    }
    hand_on(way == TO_DS ? f + 16 : f + 4, way == TO_DS ? f + 10 : f + 16, f + at + 6u, n - at - 6u, scratch, fn, ctx);
    return WIFIFRAME_TRAFFIC;
}

enum wififrame_kind wififrame_in(const uint8_t *transfer, uint32_t len, uint8_t *scratch, wififrame_fn fn, void *ctx) {
    return frames_in(transfer, len, FROM_DS, scratch, fn, ctx);
}


static bool same_address(const uint8_t *a, const uint8_t *b) {
    bool same = true;
    for (uint32_t i = 0; i < 6u; i++) {
        same = same && a[i] == b[i];
    }
    return same;
}

void wififrame_ap_drop(struct wififrame_ap *ap, uint8_t index) {
    for (uint32_t i = 0; i < WIFIFRAME_STATIONS; i++) {
        if (ap->there[i] && ap->index[i] == index) {
            ap->there[i] = false;
        }
    }
}

bool wififrame_ap_put(struct wififrame_ap *ap, uint8_t index, const uint8_t mac[6]) {
    int32_t was = wififrame_ap_station(ap, mac);
    if (was >= 0) {
        wififrame_ap_drop(ap, (uint8_t)was);
    }
    wififrame_ap_drop(ap, index);
    for (uint32_t i = 0; i < WIFIFRAME_STATIONS; i++) {
        if (!ap->there[i]) {
            ap->there[i] = true;
            ap->index[i] = index;
            memcpy(ap->mac[i], mac, 6);
            return true;
        }
    }
    return false;
}

int32_t wififrame_ap_station(const struct wififrame_ap *ap, const uint8_t mac[6]) {
    for (uint32_t i = 0; i < WIFIFRAME_STATIONS; i++) {
        if (ap->there[i] && same_address(ap->mac[i], mac)) {
            return ap->index[i];
        }
    }
    return -1;
}

/* Whether a transfer holds a frame one of the access point's stations sent to it. */
static bool from_one_of_ours(const struct wififrame_ap *ap, const uint8_t *transfer, uint32_t len) {
    const uint8_t *f = transfer + IN_HEAD;
    return len >= IN_HEAD + FRAME_HEAD && same_address(f + 4, ap->own) && wififrame_ap_station(ap, f + 10) >= 0;
}

enum wififrame_kind wififrame_in_ap(const struct wififrame_ap *ap, const uint8_t *transfer, uint32_t len, uint8_t *scratch,
                                    wififrame_fn fn, void *ctx) {
    if (transfer == NULL || len < 4u || (transfer[2] & TYPE_NOT_DATA) != 0u) {
        return WIFIFRAME_MESSAGE;
    }
    if (len > IN_FLAGS && (transfer[IN_FLAGS] & IN_MANAGEMENT) != 0u) {
        return WIFIFRAME_MESSAGE;
    }
    if (!from_one_of_ours(ap, transfer, len)) {
        return WIFIFRAME_NOTHING;
    }
    return frames_in(transfer, len, TO_DS, scratch, fn, ctx);
}

uint32_t wififrame_out_ap(const struct wififrame_ap *ap, const uint8_t *eth, uint32_t len, uint8_t *out, uint32_t room) {
    struct wififrame_link to = {.interface = ap->interface, .station = ap->broadcast, .qos = false};
    int32_t station;
    if (len < ETH_HEAD) {
        return 0;
    }
    if ((eth[0] & 1u) == 0u) {
        station = wififrame_ap_station(ap, eth);
        if (station < 0) {
            return 0;
        }
        to.station = (uint8_t)station;
    }
    return wififrame_out(&to, eth, len, out, room);
}
