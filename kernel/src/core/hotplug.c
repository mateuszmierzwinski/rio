#include "core/hotplug.h"

void hotplug_init(struct hotplug *h, bool present) {
    h->present = present;
    h->against = 0u;
}

enum hotplug_change hotplug_step(struct hotplug *h, bool level) {
    if (level == h->present) {
        h->against = 0u;
        return HOTPLUG_SAME;
    }
    h->against++;
    if (h->against < HOTPLUG_STREAK) {
        return HOTPLUG_SAME;
    }
    h->present = level;
    h->against = 0u;
    return level ? HOTPLUG_PLUGGED : HOTPLUG_UNPLUGGED;
}
