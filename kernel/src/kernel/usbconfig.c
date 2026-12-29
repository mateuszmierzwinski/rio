#include "kernel/usbconfig.h"

#include <stddef.h>

#include "core/errno.h"
#include "drivers/xhci.h"
#include "kernel/mem.h"
#include "lib/kfmt.h"

#define CONFIG_ROOM 4096u

static uint32_t asked_device, asked_offset;

/* A decimal number at `*at`, which moves past it; false when there is none. */
static bool a_number(const char *text, uint32_t n, uint32_t *at, uint32_t *out) {
    uint32_t from = *at, v = 0;
    for (; *at < n && text[*at] >= '0' && text[*at] <= '9'; (*at)++) {
        v = v * 10u + (uint32_t)(text[*at] - '0');
        v = v > 65535u ? 65535u : v;
    }
    *out = v;
    return *at != from;
}

int32_t usbconfig_ask(const char *text, uint32_t n) {
    uint32_t at = 0, device = 0, offset = 0;
    if (!a_number(text, n, &at, &device) || at >= n || text[at++] != ' ' || !a_number(text, n, &at, &offset) ||
        device >= XHCI_DEVICES || offset >= CONFIG_ROOM) {
        return KERR_INVAL;
    }
    asked_device = device;
    asked_offset = offset;
    return (int32_t)n;
}

/* The device's configuration, whole up to CONFIG_ROOM: its length, 0 when it would not be read. */
static uint32_t read_it(uint32_t device, uint8_t *buf) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    if (xhci_control(device, &get, buf) != KERR_OK && xhci_control(device, &get, buf) != KERR_OK) {
        return 0;
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    get.length = (uint16_t)(total < 9u ? 9u : total > CONFIG_ROOM ? CONFIG_ROOM : total);
    return xhci_control(device, &get, buf) == KERR_OK ? get.length : 0u;
}

uint32_t usbconfig_text(char *out, uint32_t room) {
    uint8_t *buf = kmalloc(CONFIG_ROOM);
    uint32_t len = buf != NULL ? read_it(asked_device, buf) : 0, at = 0;
    uint32_t end = asked_offset + USBCONFIG_STEP < len ? asked_offset + USBCONFIG_STEP : len;
    at = (uint32_t)kfmt_snprintf(out, room, "device %u bytes %u\n", asked_device, len);
    for (uint32_t i = asked_offset; i < end && at + 64u < room; i++) {
        if ((i - asked_offset) % 16u == 0) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "%s%04x:", i != asked_offset ? "\n" : "", i);
        }
        at += (uint32_t)kfmt_snprintf(out + at, room - at, " %02x", buf[i]);
    }
    at += (uint32_t)kfmt_snprintf(out + at, room - at, "\n");
    kfree(buf);
    return at < room ? at : room;
}
