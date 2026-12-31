/* usblist — what is on the USB, for `/proc/usb` (plan K10.1).
 *
 * A line a device: where it is plugged, who made it and what, its speed, and
 * what kinds of thing it is (its interfaces' classes, by name). A device says
 * its kinds in its configuration descriptor, every byte of which is the
 * device's: the walk is total, as `usbdesc`'s is (a length of 0 or 1, a
 * length past the end, a total that lies). Pure. */
#ifndef MINIKERN_CORE_USBLIST_H
#define MINIKERN_CORE_USBLIST_H

#include <stdint.h>

#define USBLIST_KINDS 8u

struct usblist_device {
    uint32_t number;    /* the device's number: what /dev/usbraw and /proc/usbconfig are told */
    uint32_t root_port; /* the root hub's port it is reached through, from 1 */
    uint32_t route;     /* the route string: a hub's port a nibble, lowest first; 0 on a root port */
    uint32_t speed;     /* the port's speed ID: 1 full, 2 low, 3 high, 4 and up super */
    uint16_t vendor, product;
    uint8_t device_class;
    uint8_t kinds;                /* how many of `kind` are set */
    uint8_t kind[USBLIST_KINDS];  /* its interfaces' classes, each once, in the order met */
};

/* Fills `d->kind` from `len` bytes of a configuration descriptor: each
 * interface's class once (alternate settings add nothing new), at most
 * USBLIST_KINDS. A block that is not a configuration leaves none. */
void usblist_kinds(const uint8_t *config, uint32_t len, struct usblist_device *d);

/* A class's name ("storage", "audio", "video", "hub"); "class xx" kinds have
 * the name "other". */
const char *usblist_class_name(uint8_t class_code);

/* The devices as text, a line each:
 *
 *     <n> port <root>[.<hub port>...] <vendor>:<product> <low|full|high|super> <kind>[, <kind>...]
 *
 * <n> is the device's number, which a pulled device leaves free for the next
 * (so the lines are not always numbered 0, 1, 2). A device with no interface
 * read says its device class. How many bytes; a
 * line that does not fit is left out whole. */
uint32_t usblist_text(const struct usblist_device *d, uint32_t count, char *out, uint32_t room);

#endif
