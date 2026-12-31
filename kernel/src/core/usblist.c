#include "core/usblist.h"

#include <stdbool.h>
#include <stddef.h>

#include "lib/kfmt.h"

#define DESC_CONFIGURATION 2u
#define DESC_INTERFACE 4u

static void add_kind(struct usblist_device *d, uint8_t class_code) {
    for (uint32_t i = 0; i < d->kinds; i++) {
        if (d->kind[i] == class_code) {
            return;
        }
    }
    if (d->kinds < USBLIST_KINDS) {
        d->kind[d->kinds++] = class_code;
    }
}

void usblist_kinds(const uint8_t *config, uint32_t len, struct usblist_device *d) {
    uint32_t total, at;
    d->kinds = 0;
    if (config == NULL || len < 9u || config[0] < 9u || config[1] != DESC_CONFIGURATION) {
        return;
    }
    total = (uint32_t)config[2] | ((uint32_t)config[3] << 8);
    total = total < len ? total : len;
    for (at = config[0]; at + 2u <= total; at += config[at]) {
        uint32_t length = config[at];
        if (length < 2u || at + length > total) {
            return; /* a chain that lies: what was found before stands */
        }
        if (config[at + 1u] == DESC_INTERFACE && length >= 9u) {
            add_kind(d, config[at + 5u]);
        }
    }
}

const char *usblist_class_name(uint8_t class_code) {
    switch (class_code) {
    case 0x01: return "audio";
    case 0x02: return "communications";
    case 0x03: return "input";
    case 0x06: return "pictures";
    case 0x07: return "printer";
    case 0x08: return "storage";
    case 0x09: return "hub";
    case 0x0a: return "data";
    case 0x0b: return "smart card";
    case 0x0e: return "video";
    case 0xe0: return "wireless";
    case 0xef: return "several things";
    case 0xfe: return "application";
    case 0xff: return "its maker's own";
    default: return "other";
    }
}

static const char *speed_name(uint32_t speed) {
    return speed == 2u ? "low" : speed == 1u ? "full" : speed == 3u ? "high" : speed >= 4u ? "super" : "unknown";
}

/* "port 1.3.2" from the root port and the route string's nibbles. */
static uint32_t put_where(const struct usblist_device *d, char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "port %u", d->root_port);
    for (uint32_t route = d->route; route != 0 && at < room; route >>= 4) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, ".%u", route & 0xfu);
    }
    return at;
}

/* The device's kinds by name, or its device class when no interface was read. */
static uint32_t put_kinds(const struct usblist_device *d, char *out, uint32_t room) {
    uint32_t at = 0;
    if (d->kinds == 0) {
        return (uint32_t)kfmt_snprintf(out, room, "%s", usblist_class_name(d->device_class));
    }
    for (uint32_t i = 0; i < d->kinds && at < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "%s%s", i == 0 ? "" : ", ", usblist_class_name(d->kind[i]));
    }
    return at;
}

uint32_t usblist_text(const struct usblist_device *d, uint32_t count, char *out, uint32_t room) {
    uint32_t at = 0;
    if (room == 0) {
        return 0;
    }
    out[0] = '\0';
    for (uint32_t i = 0; i < count; i++) {
        char where[40], kinds[160];
        size_t n;
        (void)put_where(&d[i], where, sizeof where);
        (void)put_kinds(&d[i], kinds, sizeof kinds);
        n = kfmt_snprintf(out + at, room - at, "%u %s %04x:%04x %s %s\n", d[i].number, where, d[i].vendor, d[i].product,
                          speed_name(d[i].speed), kinds);
        if (n >= room - at) {
            out[at] = '\0';
            break;
        }
        at += (uint32_t)n;
    }
    return at;
}
