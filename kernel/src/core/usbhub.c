/* usbhub — see usbhub.h. */
#include "core/usbhub.h"

#include <stddef.h>

#define HUB_DESCRIPTOR_TYPE 0x29u
#define HUB_DESCRIPTOR_MIN 7u /* through bHubContrCurrent, before the port bitmaps */
#define SPEED_FULL 1u
#define SPEED_LOW 2u
#define SPEED_HIGH 3u

bool usbhub_parse(const uint8_t *bytes, uint32_t len, struct usbhub_descriptor *out) {
    if (bytes == NULL || len < HUB_DESCRIPTOR_MIN || bytes[0] < HUB_DESCRIPTOR_MIN || bytes[0] > len ||
        (bytes[1] != HUB_DESCRIPTOR_TYPE && bytes[1] != USBHUB_DESCRIPTOR_SUPER) || bytes[2] == 0u) {
        return false;
    }
    out->super = bytes[1] == USBHUB_DESCRIPTOR_SUPER;
    out->ports = bytes[2] > USBHUB_PORTS_MAX ? (uint8_t)USBHUB_PORTS_MAX : bytes[2];
    out->power_on_ms = 2u * bytes[5];
    out->think_time = out->super ? 0u : (uint8_t)((bytes[3] >> 5) & 3u);
    return true;
}

bool usbhub_route(uint32_t hub_route, uint32_t hub_tier, uint32_t port, uint32_t *route) {
    if (port == 0u || port > USBHUB_PORTS_MAX || hub_tier >= USBHUB_TIERS_MAX) {
        return false;
    }
    *route = (hub_route & 0xfffffu) | (port << (4u * hub_tier));
    return true;
}

uint32_t usbhub_speed(uint32_t port_status) {
    if ((port_status & USBHUB_STATUS_LOW_SPEED) != 0u) {
        return SPEED_LOW;
    }
    return (port_status & USBHUB_STATUS_HIGH_SPEED) != 0u ? SPEED_HIGH : SPEED_FULL;
}

bool usbhub_needs_tt(uint32_t hub_speed, uint32_t speed) {
    return hub_speed == SPEED_HIGH && (speed == SPEED_LOW || speed == SPEED_FULL);
}
