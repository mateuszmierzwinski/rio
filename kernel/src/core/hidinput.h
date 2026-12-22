/* hidinput — boot-protocol reports made into the records /dev/hid gives
 * (plan E4.5).
 *
 * A record is 32 bytes and is the device's ABI: displayd reads it
 * (userland/ui/displayd/src/hid_dev.h mirrors it; change both together). A
 * pointer record carries relative motion and the buttons held after it, in
 * the order RFB and displayd's input ring use (bit 0 left, 1 middle, 2
 * right); a key record an X keysym on the US layout and whether it went down.
 *
 * **A release carries the keysym its press did.** The shift state may change
 * between the two (Shift let go before the 'A'), and a reader that matches
 * presses to releases by keysym would otherwise keep 'A' down for ever. Each
 * keyboard remembers what each usage went down as.
 *
 * The queue is bounded and keeps the newest: a reader that does not read
 * loses its oldest events, counted, and the driver never waits for it. Pure,
 * so that it is attacked on the host with any report a device could send. */
#ifndef MINIKERN_CORE_HIDINPUT_H
#define MINIKERN_CORE_HIDINPUT_H

#include <stdbool.h>
#include <stdint.h>

#include "core/hidboot.h"

#define HIDINPUT_POINTER 1u
#define HIDINPUT_KEY 2u
#define HIDINPUT_QUEUE 256u

struct hidinput_record {
    uint32_t kind;
    int32_t dx, dy;   /* pointer: motion, in the device's counts */
    uint32_t buttons; /* pointer: held after this report (bit 0 left, 1 middle, 2 right) */
    uint32_t keysym;  /* key: an X keysym */
    uint32_t down;    /* key: 1 pressed, 0 released */
    int32_t wheel;    /* pointer: positive away from the user */
    uint32_t device;  /* which device, numbered by the driver */
};

struct hidinput_keyboard {
    struct hidboot_keyboard boot;
    uint32_t sym[256]; /* what each usage went down as; 0: not down */
};

struct hidinput_queue {
    struct hidinput_record r[HIDINPUT_QUEUE];
    uint32_t head;  /* the oldest */
    uint32_t count;
    uint64_t lost;  /* dropped because nobody read */
};

/* A keyboard report into records; how many were queued. A usage with no
 * keysym on the layout yields none. */
uint32_t hidinput_keyboard(struct hidinput_keyboard *kb, uint32_t device, const uint8_t *report,
                           uint32_t len, struct hidinput_queue *q);

/* A mouse report into one record; false when the report is too short. */
bool hidinput_mouse(uint32_t device, const uint8_t *report, uint32_t len, struct hidinput_queue *q);

/* The oldest record, taken; false when there is none. */
bool hidinput_take(struct hidinput_queue *q, struct hidinput_record *out);

#endif
