/* hidboot — USB HID boot-protocol reports, read (plan E4.5).
 *
 * What a keyboard and a mouse send in the boot protocol, which every one of
 * them speaks without a report descriptor: the keyboard 8 bytes (modifier
 * bits, a reserved byte, up to six usages held), the mouse at least 3
 * (buttons, dx, dy) and a wheel byte when it has one. Pure, so that it is
 * attacked on the host (test/cve/hidboot_cve_test.c): a report comes from a
 * device, and a device can be anything plugged in.
 *
 * A keyboard report says what is held, not what changed: the change is found
 * against the last report. The "too many keys" report (every slot 0x01,
 * ErrorRollOver) says nothing about what is held and is ignored whole, as
 * HID 1.11 says, so no key is released by it. Usages map to X keysyms (the
 * US layout, as displayd's keymap), which is what displayd's input takes. */
#ifndef MINIKERN_CORE_HIDBOOT_H
#define MINIKERN_CORE_HIDBOOT_H

#include <stdbool.h>
#include <stdint.h>

#define HIDBOOT_KEYBOARD_BYTES 8u
#define HIDBOOT_KEYS 6u
#define HIDBOOT_MOUSE_MIN 3u
/* What one report can change at most: eight modifiers and six keys let go,
 * six others pressed. */
#define HIDBOOT_EVENTS_MAX 20u

/* Usages 0xE0..0xE7 are the modifiers, reported as bits; a modifier event
 * carries the usage too. */
#define HIDBOOT_USAGE_LEFT_CTRL 0xe0u

struct hidboot_keyboard {
    uint8_t mods;
    uint8_t keys[HIDBOOT_KEYS]; /* the usages held, as last reported */
};

struct hidboot_key_event {
    uint8_t usage;
    bool down;
};

struct hidboot_mouse_event {
    uint8_t buttons; /* bit 0 left, 1 right, 2 middle */
    int8_t dx, dy, wheel;
};

/* What changed since the last report, into out (room for HIDBOOT_EVENTS_MAX):
 * the count. Releases come before presses. A report of the wrong length, and
 * the rollover report, change nothing and yield 0. */
uint32_t hidboot_keyboard_report(struct hidboot_keyboard *st, const uint8_t *report, uint32_t len,
                                 struct hidboot_key_event *out);

/* A mouse report: false for one too short to be one. */
bool hidboot_mouse_report(const uint8_t *report, uint32_t len, struct hidboot_mouse_event *out);

/* The X keysym of a usage on the US layout, shifted or not; 0 for one it does
 * not have. */
uint32_t hidboot_keysym(uint8_t usage, bool shift);

/* Whether the modifier bits hold a shift. */
bool hidboot_shifted(uint8_t mods);

#endif
