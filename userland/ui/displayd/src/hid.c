#include "hid.h"

#include <stdbool.h>

static int32_t clamp(int64_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : (int32_t)v);
}

/* Each turn a press and a release, the way a VNC viewer sends a wheel. */
static void wheel(const struct hid_pointer *p, int32_t turns, const struct input_handler *h) {
    uint32_t button = turns > 0 ? HID_WHEEL_AWAY : HID_WHEEL_TOWARDS;
    int32_t n = turns > 0 ? turns : -turns;
    n = n > HID_WHEEL_TURNS_MAX ? HID_WHEEL_TURNS_MAX : n;
    for (int32_t i = 0; i < n; i++) {
        h->pointer(h->ctx, p->x, p->y, p->buttons | button);
        h->pointer(h->ctx, p->x, p->y, p->buttons);
    }
}

void hid_apply(struct hid_pointer *p, const struct hid_record *r, const struct input_handler *h) {
    if (r->kind == HID_KEY) {
        h->key(h->ctx, r->keysym, r->down != 0);
        return;
    }
    if (r->kind != HID_POINTER) {
        return;
    }
    p->x = clamp((int64_t)p->x + r->dx, 0, p->width > 0 ? p->width - 1 : 0);
    p->y = clamp((int64_t)p->y + r->dy, 0, p->height > 0 ? p->height - 1 : 0);
    p->buttons = r->buttons & 7u;
    h->pointer(h->ctx, p->x, p->y, p->buttons);
    if (r->wheel != 0) {
        wheel(p, r->wheel, h);
    }
}
