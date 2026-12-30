/* input_ring — pointer and key events into displayd (plan E4.4), in the named
 * area core.servers.display.input (plan X1.4). A writer (vncd, later the USB
 * input driver) puts events in the ring and bumps `wake`; displayd drains it
 * each frame. Go's side (userland/quokkaos/internal/adapters/inputarea)
 * mirrors this layout byte for byte: change both together.
 *
 * Everything in here is another program's: displayd reads `written` once,
 * bounds the distance to the ring's size, and clamps every coordinate. */
#ifndef DISPLAYD_INPUT_RING_H
#define DISPLAYD_INPUT_RING_H

#include <stdatomic.h>
#include <stdint.h>

#define INPUT_NAME "core.servers.display.input"
#define INPUT_DEVICE "/dev/area/" INPUT_NAME
#define INPUT_MAGIC 0x494f4952u /* "RIOI" */
#define INPUT_VERSION 1u
#define INPUT_EVENTS 256u

/* INPUT_MOTION (2026-12-30, for a mouse that is not the kernel's: a
 * Bluetooth one, plan K10.5): the pointer moved by (x, y) from wherever it
 * is, with these buttons; `keysym` holds the wheel's turns as a signed
 * number (away from the user positive). A reader that does not know the
 * kind passes it over. */
enum input_kind { INPUT_POINTER = 1, INPUT_KEY = 2, INPUT_MOTION = 3 };

struct input_event { /* 32 bytes */
    uint32_t kind;
    int32_t x, y;     /* pointer: where it is, in screen pixels; motion: how far it moved */
    uint32_t buttons; /* pointer: bit 0 left, bit 1 middle, bit 2 right */
    uint32_t keysym;  /* key: an X11 keysym, as RFB carries it */
    uint32_t down;    /* key: 1 pressed, 0 released */
    uint32_t reserved[2];
};

struct input_area {
    uint32_t magic, version;
    _Atomic uint32_t written, read; /* events, counting on past 2^32 */
    _Atomic uint32_t wake;          /* bumped (and futex-woken) at every write */
    uint32_t reserved[11];
    struct input_event event[INPUT_EVENTS];
};

#endif
