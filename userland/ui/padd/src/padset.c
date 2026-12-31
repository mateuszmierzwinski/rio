#include "padset.h"

enum padset_what padset_what(const struct padset *s, uint32_t device) {
    return device < PADSET_DEVICES ? (enum padset_what)s->what[device] : PADSET_NOT_A_PAD;
}

int padset_add(struct padset *s, uint32_t device) {
    if (device >= PADSET_DEVICES) {
        return -1;
    }
    for (uint32_t p = 0; p < PADSET_PLACES; p++) {
        if (!s->taken[p]) {
            s->taken[p] = true;
            s->what[device] = PADSET_PAD;
            s->place[device] = (uint8_t)p;
            return (int)p;
        }
    }
    s->what[device] = PADSET_NOT_A_PAD;
    return -1;
}

void padset_refuse(struct padset *s, uint32_t device) {
    if (device < PADSET_DEVICES && s->what[device] == PADSET_UNKNOWN) {
        s->what[device] = PADSET_NOT_A_PAD;
    }
}

int padset_place(const struct padset *s, uint32_t device) {
    return padset_what(s, device) == PADSET_PAD ? (int)s->place[device] : -1;
}

int padset_remove(struct padset *s, uint32_t device) {
    int place = padset_place(s, device);
    if (device < PADSET_DEVICES) {
        s->what[device] = PADSET_UNKNOWN;
    }
    if (place >= 0) {
        s->taken[place] = false;
    }
    return place;
}
