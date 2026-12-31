/* wififrame — the frames of the network on an AIC8800 Wi-Fi adapter (plan
 * K10.6): an Ethernet frame made into the transfer the adapter's firmware
 * sends, and a transfer from the firmware made back into Ethernet frames.
 *
 * Out, the firmware wants a four-byte head (the transfer's length, a type),
 * a 28-byte description of the frame (its length, both addresses, its
 * EtherType, the queue, the interface and the access point's index) and
 * the Ethernet frame's payload. It makes the 802.11 frame and ciphers it.
 *
 * In, a data unit is a 60-byte head of the firmware's and then the 802.11
 * frame, deciphered but with the cipher's eight-byte head left in. The
 * frame's own head, that cipher head and the LLC/SNAP head are taken off
 * and an Ethernet head put in their place; a frame that carries several
 * (an A-MSDU) gives several. Fragments and frames out of order are passed
 * as they come: TCP puts its own in order, and an access point fragments
 * nothing by default.
 *
 * Pure. Every length a transfer states is checked against what came. */
#ifndef MINIKERN_CORE_WIFIFRAME_H
#define MINIKERN_CORE_WIFIFRAME_H

#include <stdbool.h>
#include <stdint.h>

#define WIFIFRAME_OUT_HEAD 32u    /* before the payload in a transfer out */
#define WIFIFRAME_ETH_MAX 1514u   /* an Ethernet frame, head and payload */
#define WIFIFRAME_OUT_MAX (WIFIFRAME_OUT_HEAD + WIFIFRAME_ETH_MAX + 1u)
#define WIFIFRAME_ETHERTYPE_EAPOL 0x888eu /* the key handshake's frames: the program's, not the network's */

/* What frames to and from the access point are marked with. */
struct wififrame_link {
    uint8_t interface; /* the station interface's index */
    uint8_t station;   /* the access point's index */
    bool qos;          /* the access point does QoS */
};

/* An Ethernet frame (`len` bytes, head included) as the transfer the
 * firmware takes: its length, 0 for a frame shorter than its head, longer
 * than WIFIFRAME_ETH_MAX, or more than `room`. A transfer that would end
 * exactly on a 512-byte packet is given one byte more that its stated
 * length does not count: a transfer must end in a short packet. */
uint32_t wififrame_out(const struct wififrame_link *l, const uint8_t *eth, uint32_t len, uint8_t *out, uint32_t room);

enum wififrame_kind {
    WIFIFRAME_MESSAGE,   /* no data unit: a message, a confirmation, the firmware's log */
    WIFIFRAME_HANDSHAKE, /* a data frame of the key handshake */
    WIFIFRAME_TRAFFIC,   /* data frames, each handed to the function */
    WIFIFRAME_NOTHING,   /* a data unit with nothing in it for anyone */
};

/* One Ethernet frame taken out of a transfer. */
typedef void (*wififrame_fn)(void *ctx, const uint8_t *eth, uint32_t len);

/* What a transfer from the firmware is; for WIFIFRAME_TRAFFIC each
 * Ethernet frame in it is built in `scratch` (WIFIFRAME_ETH_MAX bytes) and
 * handed to `fn`. */
enum wififrame_kind wififrame_in(const uint8_t *transfer, uint32_t len, uint8_t *scratch, wififrame_fn fn, void *ctx);

#endif
