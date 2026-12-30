/* usbdesc — a USB configuration descriptor, read for its boot-protocol HID
 * interfaces (plan E4.5).
 *
 * A configuration descriptor is a chain of descriptors, each led by its own
 * length and type, that a device returns as one block: the configuration,
 * then each interface followed by its endpoints (and class descriptors in
 * between). Every byte of it is the device's, and a device can be anything
 * plugged in, so the walk is total: a length of 0 or 1, a length past the
 * end, a total that lies and a chain that never ends are each refused or
 * stopped, never read past (test/cve/usbdesc_cve_test.c). Pure.
 *
 * What it finds is what the HID driver needs to talk to a keyboard or a
 * mouse without its report descriptor: the interface (class 3, subclass 1,
 * protocol 1 keyboard or 2 mouse), its first interrupt IN endpoint, that
 * endpoint's largest packet and its polling interval. */
#ifndef MINIKERN_CORE_USBDESC_H
#define MINIKERN_CORE_USBDESC_H

#include <stdbool.h>
#include <stdint.h>

#define USBDESC_HID_MAX 4u /* boot interfaces kept per configuration */

enum usbdesc_boot { USBDESC_KEYBOARD = 1, USBDESC_MOUSE = 2 };

struct usbdesc_hid {
    uint8_t interface;  /* bInterfaceNumber */
    uint8_t protocol;   /* enum usbdesc_boot */
    uint8_t endpoint;   /* bEndpointAddress: number in bits 0-3, bit 7 set (IN) */
    uint8_t interval;   /* bInterval, as the device gave it (never 0 here) */
    uint16_t max_packet; /* wMaxPacketSize bits 0-10 (never 0 here) */
};

struct usbdesc_config {
    uint8_t value; /* bConfigurationValue, for SET_CONFIGURATION */
    uint8_t hid_count;
    struct usbdesc_hid hid[USBDESC_HID_MAX];
};

/* Reads `len` bytes of a configuration descriptor. KERR_INVAL when the
 * block does not start as one (shorter than 9 bytes, the wrong type, a
 * header length out of range); otherwise KERR_OK with what was found, which
 * may be no boot interface at all. The walk stops at the first descriptor
 * whose length is under 2 or runs past the end (of `len` or of the
 * descriptor's own total, whichever is less), keeping what it found before.
 * Only alternate setting 0 counts. An interface without an interrupt IN
 * endpoint, or whose endpoint says a packet of 0 or an interval of 0, is
 * left out. */
int usbdesc_parse(const uint8_t *bytes, uint32_t len, struct usbdesc_config *out);

/* A mass-storage interface that speaks SCSI over the Bulk-Only Transport
 * (class 8, subclass 6, protocol 0x50) and its two bulk endpoints. */
struct usbdesc_storage {
    uint8_t value;     /* bConfigurationValue, for SET_CONFIGURATION */
    uint8_t interface; /* bInterfaceNumber */
    uint8_t in, out;   /* the endpoints' addresses */
    uint16_t packet_in, packet_out; /* their largest packets (never 0 here) */
    uint8_t burst_in, burst_out;    /* a SuperSpeed endpoint's bMaxBurst, from its companion; 0 without one */
};

/* The first such interface in `len` bytes of a configuration descriptor,
 * with both its endpoints. KERR_INVAL for a block that is not a
 * configuration, KERR_NOENT when it has no such interface whole. The walk
 * is the same total one as `usbdesc_parse`. Only alternate setting 0. */
int usbdesc_storage(const uint8_t *bytes, uint32_t len, struct usbdesc_storage *out);

/* A Bluetooth controller's interface (class 0xE0, subclass 1, protocol 1:
 * the Bluetooth specification's USB transport, Vol 4 Part B) and the three
 * endpoints it speaks through: events come on the interrupt one, data goes
 * and comes on the bulk pair; commands go by control transfer. */
struct usbdesc_bluetooth {
    uint8_t value;     /* bConfigurationValue, for SET_CONFIGURATION */
    uint8_t interface; /* bInterfaceNumber */
    uint8_t events, in, out; /* the endpoints' addresses */
    uint8_t events_interval; /* the interrupt endpoint's bInterval (never 0 here) */
    uint16_t packet_events, packet_in, packet_out; /* their largest packets (never 0 here) */
};

/* The first such interface in `len` bytes of a configuration descriptor,
 * with all three endpoints. KERR_INVAL for a block that is not a
 * configuration, KERR_NOENT when it has no such interface whole. The walk
 * is the same total one as `usbdesc_parse`. Only alternate setting 0. */
int usbdesc_bluetooth(const uint8_t *bytes, uint32_t len, struct usbdesc_bluetooth *out);

/* The xHCI endpoint context's Interval for an interrupt endpoint (xHCI
 * 6.2.3.6): the period is 2^Interval x 125 us. Full and low speed give
 * bInterval in milliseconds (1-255), high and super speed as 2^(b-1)
 * microframes (1-16). Clamped to what the field allows. `speed` is the
 * port's speed ID: 1 full, 2 low, 3 high, 4 and up super. */
uint8_t usbdesc_xhci_interval(uint32_t speed, uint8_t b_interval);

/* The xHCI device context index of an endpoint address: 2n for OUT, 2n+1
 * for IN, so endpoint 1 IN is 3. 0 for endpoint 0 or a number past 15. */
uint32_t usbdesc_dci(uint8_t endpoint_address);

#endif
