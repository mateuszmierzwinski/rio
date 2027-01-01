/* wifiusb — a USB Wi-Fi adapter's transport, the pure part (plan K10.6).
 *
 * The kernel's part of Wi-Fi is, as with Bluetooth (kernel/usbbt.h), the
 * transport: the adapter's bulk endpoints as /dev/wifi, and later the
 * frames that are the network's. Uploading the adapter's firmware,
 * scanning, joining and the key handshake are a program's (wifid).
 *
 * The one adapter known is AICSemi's AIC8800: a69c:8800 while it waits for
 * its firmware, a69c:8801 once the firmware runs. Its Wi-Fi interface is
 * its maker's own (class ff) with a bulk IN endpoint, a bulk OUT endpoint
 * and, once the firmware runs, a second bulk OUT endpoint for messages.
 *
 * What is read from /dev/wifi, one packet a read, its kind first:
 *
 *     01 <bytes>            one transfer from the adapter's bulk IN endpoint
 *     02 <product:2>        an adapter is there (little-endian product id)
 *     03                    the adapter went (pulled out, or starting its firmware)
 *
 * What is written, one transfer a write, where it goes first:
 *
 *     00 <bytes>            to the bulk OUT endpoint
 *     01 <bytes>            to the message endpoint (the bulk OUT one when there is no other)
 *     02 <interface> <station> <qos> <address:6> <keep>
 *                           the link is up: the adapter has joined a network and
 *                           carries the kernel's from now on, as this station.
 *                           keep 1: the computer's set address stays (the same
 *                           network reached another way); 0: DHCP asks anew
 *     03                    the link is down: the wired card carries the network again
 *     04 <interface> <broadcast> <address:6>
 *                           the adapter is an access point (plan K11.6): it carries
 *                           a network of this computer's own, with this address;
 *                           frames to everybody go to the station index `broadcast`.
 *                           03 ends it
 *     05 <1 joined, 0 left> <station> <address:6>
 *                           a station of the access point joined (its frames go to
 *                           the firmware's index `station`) or left
 *
 * Pure: which endpoints a configuration has, and the queue of what is to
 * be read. */
#ifndef MINIKERN_CORE_WIFIUSB_H
#define MINIKERN_CORE_WIFIUSB_H

#include <stdbool.h>
#include <stdint.h>

#define WIFIUSB_VENDOR 0xa69cu
#define WIFIUSB_PRODUCT_BOOT 0x8800u    /* waiting for its firmware */
#define WIFIUSB_PRODUCT_RUNNING 0x8801u /* its firmware runs */

#define WIFIUSB_BYTES 1u /* read */
#define WIFIUSB_CAME 2u
#define WIFIUSB_WENT 3u
#define WIFIUSB_TO_DATA 0u /* written */
#define WIFIUSB_TO_MESSAGES 1u
#define WIFIUSB_LINK_UP 2u
#define WIFIUSB_LINK_DOWN 3u
#define WIFIUSB_LINK_UP_BYTES 11u /* the whole write */
#define WIFIUSB_AP_UP 4u
#define WIFIUSB_AP_STATION 5u
#define WIFIUSB_AP_BYTES 9u /* either of the two, whole */

#define WIFIUSB_TRANSFER_MAX 16384u /* one transfer in */
#define WIFIUSB_WRITE_MAX 4096u     /* one transfer out, with the byte that leads it */

/* Whether this vendor and product is an adapter the kernel carries. */
bool wifiusb_known(uint16_t vendor, uint16_t product);

struct wifiusb_endpoints {
    uint8_t value;           /* bConfigurationValue */
    uint8_t in, out, messages; /* addresses; messages is 0 when there is no second bulk OUT */
    uint16_t packet_in, packet_out, packet_messages;
};

/* The Wi-Fi interface's endpoints in `len` bytes of a configuration
 * descriptor: the first interface of class ff that has a bulk IN and a bulk
 * OUT endpoint; its second bulk OUT, when it has one, is the messages'.
 * False when there is no such interface. */
bool wifiusb_endpoints(const uint8_t *config, uint32_t len, struct wifiusb_endpoints *out);

/* The packets waiting to be read, oldest first, in room the caller gives.
 * One that finds no room is lost and counted: what is there already is
 * older, and a message's answer among it is waited for. */
struct wifiusb_queue {
    uint8_t *bytes;
    uint32_t room, first, used, packets;
    uint64_t lost;
};

void wifiusb_queue_begin(struct wifiusb_queue *q, uint8_t *bytes, uint32_t room);

/* A packet `kind data[n]` kept; false when it was lost. */
bool wifiusb_queue_put(struct wifiusb_queue *q, uint8_t kind, const uint8_t *data, uint32_t n);

/* The oldest packet's length (its kind and its data), 0 with none. */
uint32_t wifiusb_queue_next(const struct wifiusb_queue *q);

/* The oldest packet taken into `out`: its length, 0 with none or less room than it needs (it stays). */
uint32_t wifiusb_queue_take(struct wifiusb_queue *q, uint8_t *out, uint32_t room);

#endif
