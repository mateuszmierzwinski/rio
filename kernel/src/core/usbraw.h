/* usbraw — a USB device the kernel has no driver for, in a program's hands
 * (plan K10.13; Matt, 2026-12-30: "Pads can be userspace if possible, loaded
 * on demand. Kernel can introduce interfacing for general pads and support
 * can be in userspace").
 *
 * The kernel's part is the transport and nothing else, as with Bluetooth
 * (kernel/usbbt.h): a program that holds /dev/usbraw makes control requests
 * of a device, has one of its interrupt IN endpoints listened to, and reads
 * the reports as they come. What the device is (a game pad, and which) and
 * what its bytes mean is the program's to know.
 *
 * Only a device that is its maker's own may be held this way (its device
 * class is 0xff, or every interface of its configuration is): a keyboard, a
 * disk, a sound device, a camera and a hub are the kernel's, and a program
 * that could speak to them behind its back could break them.
 *
 * What is written, one request a write:
 *
 *     01 <device> <type> <request> <value:2> <index:2> <length:2> [data]
 *         a control request (the bytes of its setup packet, little-endian).
 *         An OUT request carries `length` bytes of data. Answered by a
 *         packet 03 (below), which is there when the write returns.
 *     02 <device> <configuration> <endpoint> <packet:2> <interval>
 *         the interrupt IN endpoint `endpoint` (bit 7 set) made ready with
 *         its largest packet and its bInterval, the device given
 *         configuration `configuration`, and the endpoint listened to.
 *
 * What is read, one packet a read:
 *
 *     01 <device> <endpoint> <bytes>   a report from a listened-to endpoint
 *     02 <device> 00                   the device was pulled out
 *     03 <device> <result> [bytes]     a control request's answer: 0, or the
 *                                      kernel's error made positive (5: the
 *                                      device refused); an IN request's data
 *
 * Pure: what a written request says, and the queue of what is to be read. */
#ifndef MINIKERN_CORE_USBRAW_H
#define MINIKERN_CORE_USBRAW_H

#include <stdbool.h>
#include <stdint.h>

#define USBRAW_CONTROL 1u /* written */
#define USBRAW_LISTEN 2u

#define USBRAW_REPORT 1u /* read */
#define USBRAW_GONE 2u
#define USBRAW_ANSWER 3u

#define USBRAW_DATA_MAX 256u /* a control request's data, a report */
#define USBRAW_HEAD 3u       /* what leads a packet that is read */
#define USBRAW_PACKET_MAX (USBRAW_HEAD + USBRAW_DATA_MAX)
#define USBRAW_WRITE_MAX (10u + USBRAW_DATA_MAX)
#define USBRAW_QUEUE 8192u

struct usbraw_control {
    uint8_t device, type, request;
    uint16_t value, index, length;
    const uint8_t *data; /* an OUT request's `length` bytes, inside what was written; NULL otherwise */
};

struct usbraw_listen {
    uint8_t device, configuration, endpoint, interval;
    uint16_t packet;
};

/* The control request in the `n` bytes written: KERR_OK, or KERR_INVAL for
 * one that is not whole, is longer than it says, asks for more than
 * USBRAW_DATA_MAX, or is one a program may not make: SET_ADDRESS, which
 * would leave the kernel speaking to a device that is no longer there. */
int usbraw_parse_control(const uint8_t *bytes, uint32_t n, struct usbraw_control *out);

/* The listening request in the `n` bytes written: KERR_OK, or KERR_INVAL
 * for one that is not exactly whole, names an OUT endpoint or endpoint 0, a
 * packet of 0 or over USBRAW_DATA_MAX, or an interval of 0. */
int usbraw_parse_listen(const uint8_t *bytes, uint32_t n, struct usbraw_listen *out);

/* The first interrupt IN endpoint in `len` bytes of a configuration
 * descriptor, as a listening request for it (the configuration's value, the
 * endpoint, its packet and interval; the device is the caller's to fill):
 * false when the configuration has none. */
bool usbraw_first_interrupt_in(const uint8_t *config, uint32_t len, struct usbraw_listen *out);

/* Whether a device may be held by a program: its device class is its
 * maker's own (0xff), or its configuration (`len` bytes; none: 0) has
 * interfaces and each one's class is. */
bool usbraw_may_hold(uint8_t device_class, const uint8_t *config, uint32_t len);

/* ── bulk transfers: /dev/usbbulk (plan K10.4: phones) ───────────────────
 *
 * A second node with a holder of its own (a pad service holds /dev/usbraw
 * all day), for devices that speak over a pair of bulk endpoints: a phone
 * or a camera that gives its files (PTP, MTP), Android's debugger and its
 * boot loader. Written there, one request a write, each answered by one
 * packet that is there when the write returns:
 *
 *     01 ...                     a control request, as above; answered 03
 *     04 <device> <configuration> <out> <in> <out packet:2> <in packet:2>
 *         the two bulk endpoints made ready and the device given the
 *         configuration. Answered `04 <device> <result>`.
 *     05 <device> <data>         the data (1 to USBRAW_BULK_MAX bytes) sent.
 *                                Answered `05 <device> <result> <moved:4>`.
 *     06 <device> <length:4>     up to `length` bytes asked of the device.
 *                                Answered `06 <device> <result> <bytes>`.
 *
 * A result is 0 or the kernel's error made positive: 32 for an endpoint
 * that stalled (its halt is the program's to clear, by a control request),
 * 110 for a device that did not answer in thirty seconds. */
#define USBRAW_BULK_OPEN 4u
#define USBRAW_BULK_OUT 5u
#define USBRAW_BULK_IN 6u
#define USBRAW_BULK_MAX 32768u       /* one transfer */
#define USBRAW_BULK_PACKET_MAX 1024u /* an endpoint's largest packet: SuperSpeed's */
#define USBRAW_BULK_ANSWER_MAX (USBRAW_HEAD + USBRAW_BULK_MAX)

struct usbraw_bulk_open {
    uint8_t device, configuration, out, in;
    uint16_t packet_out, packet_in;
};

struct usbraw_bulk_move {
    uint8_t device;
    uint32_t length;     /* bytes to send, or the most to take */
    const uint8_t *data; /* what to send, inside what was written; NULL for a request to take */
};

/* The request in the `n` bytes written: KERR_OK, or KERR_INVAL for one that
 * is not whole, names endpoint 0 or an endpoint of the wrong direction, a
 * packet of 0 or over USBRAW_BULK_PACKET_MAX, or no data or more than
 * USBRAW_BULK_MAX. */
int usbraw_parse_bulk_open(const uint8_t *bytes, uint32_t n, struct usbraw_bulk_open *out);
int usbraw_parse_bulk_out(const uint8_t *bytes, uint32_t n, struct usbraw_bulk_move *out);
int usbraw_parse_bulk_in(const uint8_t *bytes, uint32_t n, struct usbraw_bulk_move *out);

/* Whether a device may be held through /dev/usbbulk: its device class is
 * its maker's own (0xff), or its configuration has interfaces and each is
 * its maker's own or a still-image one (6: PTP, MTP). A phone that also
 * shows a disk or a sound card is the kernel's. */
bool usbraw_may_hold_in_bulk(uint8_t device_class, const uint8_t *config, uint32_t len);

/* An interface with a bulk endpoint each way: what a program opens. */
struct usbraw_bulk_interface {
    uint8_t number, class, subclass, protocol, configuration, out, in;
    uint16_t packet_out, packet_in;
};

/* The interfaces in `len` bytes of a configuration descriptor that have a
 * bulk OUT and a bulk IN endpoint (their first setting, the first endpoint
 * of each direction), into `out`: how many, at most `max`. */
uint32_t usbraw_bulk_interfaces(const uint8_t *config, uint32_t len, struct usbraw_bulk_interface *out, uint32_t max);

/* The packets waiting to be read, oldest first. One that finds no room
 * pushes the oldest out (a pad's newest report is the one that matters) and
 * each pushed out is counted. */
struct usbraw_queue {
    uint8_t bytes[USBRAW_QUEUE];
    uint32_t first, used; /* where the oldest starts, bytes in use */
    uint32_t packets;
    uint64_t lost;
};

void usbraw_queue_begin(struct usbraw_queue *q);

/* A packet `kind device third data[n]` kept; false for more data than USBRAW_DATA_MAX. */
bool usbraw_queue_put(struct usbraw_queue *q, uint8_t kind, uint8_t device, uint8_t third, const uint8_t *data, uint32_t n);

/* The oldest packet's length, 0 with none. */
uint32_t usbraw_queue_next(const struct usbraw_queue *q);

/* The oldest packet taken into `out`: its length, 0 with none or less room than it needs (it stays). */
uint32_t usbraw_queue_take(struct usbraw_queue *q, uint8_t *out, uint32_t room);

#endif
