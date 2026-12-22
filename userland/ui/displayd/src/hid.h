/* hid — /dev/hid's records into displayd's input (plan E4.5): a USB keyboard
 * and mouse at the board, beside the ring vncd writes.
 *
 * A record is the kernel's struct hidinput_record
 * (kernel/src/core/hidinput.h), mirrored here byte for byte: change both
 * together. The mouse's motion is relative, so the pointer is kept here,
 * moved and held inside the screen; it starts where the window manager has
 * it, so a VNC viewer and a mouse at the board move one pointer. A wheel
 * turn becomes RFB's wheel buttons (bit 3 away from the user, bit 4
 * towards), pressed and let go, as a VNC viewer sends it. */
#ifndef DISPLAYD_HID_H
#define DISPLAYD_HID_H

#include <stdint.h>

#include "input.h"

#define HID_DEVICE "/dev/hid"
#define HID_POINTER 1u
#define HID_KEY 2u
#define HID_WHEEL_AWAY (1u << 3)
#define HID_WHEEL_TOWARDS (1u << 4)
#define HID_WHEEL_TURNS_MAX 8 /* turns of one record passed on; more is noise */

struct hid_record { /* 32 bytes */
    uint32_t kind;
    int32_t dx, dy;
    uint32_t buttons; /* bit 0 left, 1 middle, 2 right */
    uint32_t keysym;
    uint32_t down;
    int32_t wheel;
    uint32_t device;
};

struct hid_pointer {
    int32_t x, y;
    uint32_t buttons;
    int32_t width, height; /* the screen: the pointer stays inside */
};

/* One record into h: a key as it is; motion moved from p, held inside the
 * screen, with the buttons it carries; each wheel turn a press and a release
 * of a wheel button. Any other kind is ignored. */
void hid_apply(struct hid_pointer *p, const struct hid_record *r, const struct input_handler *h);

/* /dev/hid opened for reading without waiting: the descriptor, or -1 (no
 * keyboard or mouse, or another program holds it). */
int hid_open(void);

/* Every record waiting, applied through hid_apply; how many. Bounded: a
 * frame reads at most a few hundred. */
uint32_t hid_drain(int fd, struct hid_pointer *p, const struct input_handler *h);

#endif
