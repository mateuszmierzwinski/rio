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
