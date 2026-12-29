#include "core/usbevents.h"

static uint32_t type_of(const struct usbevent *e) {
    return (e->control >> 10) & 0x3fu;
}

bool usbevents_is(const struct usbevent *e, const struct usbevents_wanted *wanted) {
    if (type_of(e) != wanted->type) {
        return false;
    }
    if (wanted->type != USBEVENTS_TRANSFER) {
        return true;
    }
    return e->control >> 24 == wanted->slot && ((e->control >> 16) & 0x1fu) == wanted->endpoint;
}

bool usbevents_worth_keeping(const struct usbevent *e) {
    return type_of(e) == USBEVENTS_TRANSFER || type_of(e) == USBEVENTS_PORT;
}

void usbevents_keep(struct usbevents *q, const struct usbevent *e) {
    if (q->count == USBEVENTS_KEPT) {
        q->lost++;
        return;
    }
    q->kept[(q->first + q->count) % USBEVENTS_KEPT] = *e;
    q->count++;
}

bool usbevents_take(struct usbevents *q, struct usbevent *out) {
    if (q->count == 0) {
        return false;
    }
    *out = q->kept[q->first];
    q->first = (q->first + 1u) % USBEVENTS_KEPT;
    q->count--;
    return true;
}

bool usbevents_take_wanted(struct usbevents *q, const struct usbevents_wanted *wanted, struct usbevent *out) {
    for (uint32_t i = 0; i < q->count; i++) {
        uint32_t at = (q->first + i) % USBEVENTS_KEPT;
        if (!usbevents_is(&q->kept[at], wanted)) {
            continue;
        }
        *out = q->kept[at];
        for (uint32_t k = i; k + 1u < q->count; k++) { /* the ones behind it move up: their order stays */
            q->kept[(q->first + k) % USBEVENTS_KEPT] = q->kept[(q->first + k + 1u) % USBEVENTS_KEPT];
        }
        q->count--;
        return true;
    }
    return false;
}

void usbevents_forget(struct usbevents *q) {
    q->first = q->count = 0;
}
