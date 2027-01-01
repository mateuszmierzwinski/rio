/* pads — game controllers as the desktop knows them (plan K10.13).
 *
 * The pad service (`rio-padd`) holds the kernel's /dev/usbraw, knows the
 * pads' own protocols and writes what each pad is doing into a named area
 * (`PADS_DEVICE`). The desktop reads the area and hands the window in front
 * an `EV_PAD` event whenever a pad changes, comes or goes; a program never
 * maps the area itself. One layout is known: the Xbox one (two sticks, two
 * triggers, a direction pad, A B X Y, two bumpers, Back, Start, Home, a
 * press on each stick).
 *
 * A slot's `changes` is odd while the service writes it. A reader copies
 * and reads `changes` again: the copy counts when it was even and is
 * unchanged. */
#ifndef RIO_PADS_H
#define RIO_PADS_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "window_proto.h"

#define PADS_DEVICE "/dev/area/core.servers.input.pads"
#define PADS_BYTES 4096u
#define PADS_MAGIC 0x53444150u /* "PADS" */
#define PADS_MAX 4u
#define PAD_NAME_MAX 32u

/* The buttons, a bit each (the order an Xbox 360 pad sends them in). */
enum pad_button {
    PAD_UP = 1u << 0,
    PAD_DOWN = 1u << 1,
    PAD_LEFT = 1u << 2,
    PAD_RIGHT = 1u << 3,
    PAD_START = 1u << 4,
    PAD_BACK = 1u << 5,
    PAD_LEFT_STICK = 1u << 6,  /* the stick pressed in */
    PAD_RIGHT_STICK = 1u << 7,
    PAD_LEFT_BUMPER = 1u << 8,
    PAD_RIGHT_BUMPER = 1u << 9,
    PAD_HOME = 1u << 10,
    PAD_A = 1u << 12,
    PAD_B = 1u << 13,
    PAD_X = 1u << 14,
    PAD_Y = 1u << 15,
};

/* What a pad is doing. Sticks: -32768..32767, right and up positive.
 * Triggers: 0 (let go) to 255. */
struct pad_state {
    uint16_t buttons;
    uint8_t left_trigger, right_trigger;
    int16_t left_x, left_y, right_x, right_y;
};

struct pad_slot { /* 64 bytes */
    _Atomic uint32_t changes; /* odd: being written */
    uint32_t present;         /* 1 while a pad is in this place */
    uint16_t vendor, product;
    struct pad_state state;
    char name[PAD_NAME_MAX]; /* terminated */
    uint32_t reserved[2];
};

struct pads_area {
    uint32_t magic;
    _Atomic uint32_t changes; /* counts every write to any slot: a reader with the same count has nothing to read */
    uint32_t reserved[14];
    struct pad_slot pad[PADS_MAX];
};

_Static_assert(sizeof(struct pad_state) == 12u, "the state's layout");
_Static_assert(sizeof(struct pad_slot) == 64u, "the slot's layout");
_Static_assert(sizeof(struct pads_area) <= PADS_BYTES, "the area holds the layout");

/* A pad as a reader holds it: one slot's copy. */
struct pad {
    bool present;
    uint16_t vendor, product;
    struct pad_state state;
    char name[PAD_NAME_MAX];
};

/* The area mapped: for the service to write (it is cleared and marked), or
 * for the desktop to read. NULL when this program may not have it. */
struct pads_area *pads_open(bool writer);

/* The service's: pad `n` is here with this name, is doing this, is gone. */
void pads_put(struct pads_area *a, uint32_t n, uint16_t vendor, uint16_t product, const char *name);
void pads_move(struct pads_area *a, uint32_t n, const struct pad_state *s);
void pads_gone(struct pads_area *a, uint32_t n);

/* Pad `n` copied whole: false when it could not be read whole in a few
 * tries (the writer died in it) or the area is not a pad area. */
bool pads_take(const struct pads_area *a, uint32_t n, struct pad *out);

/* An Xbox 360 pad's 20-byte report (00 14, buttons, triggers, sticks) as a
 * state: false for any other packet (its light's and its headset's). */
bool pads_xbox360_report(const uint8_t *report, uint32_t length, struct pad_state *out);

/* Whether a USB configuration descriptor is an Xbox 360 pad's: an
 * interface of class ff, subclass 5d, protocol 01. */
bool pads_is_xbox360(const uint8_t *config, uint32_t length);

/* The first Xbox pad (2001, on its cable's USB adapter): an interface of
 * class 58, subclass 42. Its report is 20 bytes too (00 14), laid out
 * otherwise: the direction pad, Start, Back and the sticks' presses as
 * bits, then A B X Y Black White and the triggers as how hard each is
 * pressed, then the sticks. Black is given as the right bumper and White
 * as the left one, which took their places on later pads. */
bool pads_is_xbox_original(const uint8_t *config, uint32_t length);
bool pads_xbox_original_report(const uint8_t *report, uint32_t length, struct pad_state *out);

/* A pad as the event a window is handed (EV_PAD), and back:
 *   keysym: which pad (0..PADS_MAX-1)    down: 1 here, 0 gone
 *   buttons: the buttons, the left trigger << 16, the right << 24
 *   x: left stick, x in the low 16 bits and y in the high
 *   y: right stick the same way          ok: vendor << 16 | product */
struct window_event pads_event(uint32_t handle, uint32_t n, const struct pad *p);
uint32_t pads_event_pad(const struct window_event *e, struct pad *out);

/* A pad as keys, for a game that knows only keys (Matt's K10.13: "a game is
 * played with one"): the direction pad and the left stick are the arrow
 * keys, A is Space, B is Escape, Start is Return, Back is P (a game's
 * pause), X is N (a new game). */
#define PADS_KEYS 9u
#define PADS_STICK_AS_KEY 14000 /* of 32767: the stick this far over is an arrow key held */

struct pads_keys {
    uint32_t held; /* a bit a key of the table, as last said */
};

struct pads_key_change {
    uint32_t keysym;
    bool down;
};

/* The keys that went down or up with an EV_PAD event, into `out`: how
 * many. A pad that is gone lets every key go. */
uint32_t pads_keys_changed(struct pads_keys *k, const struct window_event *e, struct pads_key_change out[PADS_KEYS]);

#endif
