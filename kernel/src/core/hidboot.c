#include "core/hidboot.h"

#include <stddef.h>

#define ROLLOVER 0x01u /* ErrorRollOver: too many keys held to say which */
#define MODIFIERS 8u
#define SHIFT_BITS 0x22u /* left and right shift */

/* ── the keyboard ─────────────────────────────────────────────────────── */

static bool holds(const uint8_t *keys, uint8_t usage) {
    for (uint32_t i = 0; i < HIDBOOT_KEYS; i++) {
        if (keys[i] == usage) {
            return true;
        }
    }
    return false;
}

static bool is_rollover(const uint8_t *keys) {
    for (uint32_t i = 0; i < HIDBOOT_KEYS; i++) {
        if (keys[i] != ROLLOVER) {
            return false;
        }
    }
    return true;
}

/* Usages 0..3 (none, the three error codes) are never keys. */
static bool is_key(uint8_t usage) {
    return usage > 3u;
}

/* The modifier bits that changed, as events: released ones, then pressed. */
static uint32_t modifier_events(uint8_t was, uint8_t now, struct hidboot_key_event *out, uint32_t n) {
    for (uint32_t pass = 0; pass < 2u; pass++) {
        for (uint32_t bit = 0; bit < MODIFIERS; bit++) {
            bool held_before = ((was >> bit) & 1u) != 0, held_now = ((now >> bit) & 1u) != 0;
            if (held_before != held_now && held_now == (pass == 1u)) {
                out[n++] = (struct hidboot_key_event){(uint8_t)(HIDBOOT_USAGE_LEFT_CTRL + bit), held_now};
            }
        }
    }
    return n;
}

/* Keys in `from` and not in `against`, as events of `down`; each once. */
static uint32_t key_events(const uint8_t *from, const uint8_t *against, bool down, struct hidboot_key_event *out,
                           uint32_t n) {
    for (uint32_t i = 0; i < HIDBOOT_KEYS; i++) {
        uint8_t u = from[i];
        bool seen = false;
        for (uint32_t k = 0; k < i; k++) {
            seen = seen || from[k] == u; /* a usage repeated in one report counts once */
        }
        if (is_key(u) && !seen && !holds(against, u) && n < HIDBOOT_EVENTS_MAX) {
            out[n++] = (struct hidboot_key_event){u, down};
        }
    }
    return n;
}

uint32_t hidboot_keyboard_report(struct hidboot_keyboard *st, const uint8_t *report, uint32_t len,
                                 struct hidboot_key_event *out) {
    const uint8_t *keys;
    uint32_t n;
    if (report == NULL || len != HIDBOOT_KEYBOARD_BYTES) {
        return 0;
    }
    keys = report + 2; /* after the test: arithmetic on NULL is undefined */
    if (is_rollover(keys)) {
        return 0;
    }
    n = modifier_events(st->mods, report[0], out, 0);
    n = key_events(st->keys, keys, false, out, n);
    n = key_events(keys, st->keys, true, out, n);
    st->mods = report[0];
    for (uint32_t i = 0; i < HIDBOOT_KEYS; i++) {
        st->keys[i] = keys[i];
    }
    return n;
}

/* ── the mouse ────────────────────────────────────────────────────────── */

bool hidboot_mouse_report(const uint8_t *report, uint32_t len, struct hidboot_mouse_event *out) {
    if (report == NULL || len < HIDBOOT_MOUSE_MIN) {
        return false;
    }
    out->buttons = (uint8_t)(report[0] & 0x07u);
    out->dx = (int8_t)report[1];
    out->dy = (int8_t)report[2];
    out->wheel = len > HIDBOOT_MOUSE_MIN ? (int8_t)report[3] : 0;
    return true;
}

/* ── usages to keysyms (the US layout) ───────────────────────────────── */

bool hidboot_shifted(uint8_t mods) {
    return (mods & SHIFT_BITS) != 0;
}

/* The printable keys from usage 0x1E ('1') to 0x38 ('/'), unshifted then
 * shifted; 0 where the usage is no printable key (Enter, Escape, ...). */
static const char digits_and_marks[2][27] = {
    {'1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 0, 0, 0, 0, ' ', '-', '=', '[', ']', '\\', 0, ';', '\'', '`',
     ',', '.', '/'},
    {'!', '@', '#', '$', '%', '^', '&', '*', '(', ')', 0, 0, 0, 0, ' ', '_', '+', '{', '}', '|', 0, ':', '"', '~',
     '<', '>', '?'},
};

/* The keys that are not characters, by usage: X's keysyms for them. */
struct named_key {
    uint8_t usage;
    uint32_t keysym;
};

static const struct named_key named_keys[] = {
    {0x28, 0xff0d}, {0x29, 0xff1b}, {0x2a, 0xff08}, {0x2b, 0xff09}, {0x39, 0xffe5}, {0x3a, 0xffbe},
    {0x3b, 0xffbf}, {0x3c, 0xffc0}, {0x3d, 0xffc1}, {0x3e, 0xffc2}, {0x3f, 0xffc3}, {0x40, 0xffc4},
    {0x41, 0xffc5}, {0x42, 0xffc6}, {0x43, 0xffc7}, {0x44, 0xffc8}, {0x45, 0xffc9}, {0x46, 0xff61},
    {0x49, 0xff63},
    {0x4a, 0xff50}, {0x4b, 0xff55}, {0x4c, 0xffff}, {0x4d, 0xff57}, {0x4e, 0xff56}, {0x4f, 0xff53},
    {0x50, 0xff51}, {0x51, 0xff54}, {0x52, 0xff52}, {0xe0, 0xffe3}, {0xe1, 0xffe1}, {0xe2, 0xffe9},
    {0xe3, 0xffeb}, {0xe4, 0xffe4}, {0xe5, 0xffe2}, {0xe6, 0xffea}, {0xe7, 0xffec},
};

static uint32_t named_keysym(uint8_t usage) {
    for (size_t i = 0; i < sizeof named_keys / sizeof named_keys[0]; i++) {
        if (named_keys[i].usage == usage) {
            return named_keys[i].keysym;
        }
    }
    return 0;
}

uint32_t hidboot_keysym(uint8_t usage, bool shift) {
    if (usage >= 0x04u && usage <= 0x1du) { /* 'a' .. 'z' */
        return (uint32_t)((shift ? 'A' : 'a') + (usage - 0x04u));
    }
    if (usage >= 0x1eu && usage <= 0x38u && digits_and_marks[shift ? 1 : 0][usage - 0x1eu] != 0) {
        return (uint32_t)(uint8_t)digits_and_marks[shift ? 1 : 0][usage - 0x1eu];
    }
    return named_keysym(usage);
}
