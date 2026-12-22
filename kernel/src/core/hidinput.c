/* hidinput — see hidinput.h. */
#include "core/hidinput.h"

#include <stddef.h>

static void put(struct hidinput_queue *q, const struct hidinput_record *r) {
    if (q->count == HIDINPUT_QUEUE) {
        q->head = (q->head + 1u) % HIDINPUT_QUEUE; /* the oldest goes */
        q->count--;
        q->lost++;
    }
    q->r[(q->head + q->count) % HIDINPUT_QUEUE] = *r;
    q->count++;
}

bool hidinput_take(struct hidinput_queue *q, struct hidinput_record *out) {
    if (q->count == 0u) {
        return false;
    }
    *out = q->r[q->head];
    q->head = (q->head + 1u) % HIDINPUT_QUEUE;
    q->count--;
    return true;
}

/* The keysym a key event is reported as: at a press, the layout's under the
 * shift held now, remembered; at a release, what the press was. */
static uint32_t keysym_of(struct hidinput_keyboard *kb, const struct hidboot_key_event *e) {
    uint32_t sym;
    if (e->down) {
        sym = hidboot_keysym(e->usage, hidboot_shifted(kb->boot.mods));
        kb->sym[e->usage] = sym;
        return sym;
    }
    sym = kb->sym[e->usage];
    kb->sym[e->usage] = 0u;
    return sym;
}

uint32_t hidinput_keyboard(struct hidinput_keyboard *kb, uint32_t device, const uint8_t *report,
                           uint32_t len, struct hidinput_queue *q) {
    struct hidboot_key_event ev[HIDBOOT_EVENTS_MAX];
    uint32_t n = hidboot_keyboard_report(&kb->boot, report, len, ev), queued = 0;
    for (uint32_t i = 0; i < n && i < HIDBOOT_EVENTS_MAX; i++) {
        struct hidinput_record r = {.kind = HIDINPUT_KEY, .device = device};
        r.keysym = keysym_of(kb, &ev[i]);
        r.down = ev[i].down ? 1u : 0u;
        if (r.keysym != 0u) {
            put(q, &r);
            queued++;
        }
    }
    return queued;
}

/* A report's signed byte (motion, the wheel) as a count: two's complement
 * read through its unsigned value, so the sign is taken on purpose. */
static int32_t signed_count(int8_t v) {
    uint8_t raw = (uint8_t)v;
    return raw < 0x80u ? (int32_t)raw : (int32_t)raw - 0x100;
}

/* HID's button order (left, right, middle) as RFB's (left, middle, right). */
static uint32_t rfb_buttons(uint8_t hid) {
    return (hid & 1u) | ((hid & 4u) >> 1) | ((hid & 2u) << 1);
}

bool hidinput_mouse(uint32_t device, const uint8_t *report, uint32_t len, struct hidinput_queue *q) {
    struct hidboot_mouse_event m;
    struct hidinput_record r = {.kind = HIDINPUT_POINTER, .device = device};
    if (!hidboot_mouse_report(report, len, &m)) {
        return false;
    }
    r.dx = signed_count(m.dx);
    r.dy = signed_count(m.dy);
    r.wheel = signed_count(m.wheel);
    r.buttons = rfb_buttons(m.buttons);
    put(q, &r);
    return true;
}
