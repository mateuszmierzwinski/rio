/* usbhub — what a USB 2.0 hub says, read, and how a device behind one is
 * addressed (plan E4.5: the board's keyboard sits behind the VL805's hub).
 *
 * Pure, because the hub descriptor and every port status are the device's
 * words (test/cve/usbhub_cve_test.c), and because a route string or a
 * transaction translator set wrong makes a device that never answers, which
 * says nothing about why.
 *
 * xHCI addresses a device behind hubs by a route string: one nibble per hub
 * tier, the port on that hub (1-15), the root hub's own port kept apart in
 * the slot context. A low- or full-speed device behind a high-speed hub is
 * reached through that hub's transaction translator, which the slot context
 * names by the hub's slot and the port. */
#ifndef MINIKERN_CORE_USBHUB_H
#define MINIKERN_CORE_USBHUB_H

#include <stdbool.h>
#include <stdint.h>

#define USBHUB_TIERS_MAX 5u   /* route-string nibbles: hubs below the root hub */
#define USBHUB_PORTS_MAX 15u  /* a route nibble's largest port */

/* wPortStatus and wPortChange bits (USB 2.0, 11.24.2.7). */
#define USBHUB_STATUS_CONNECTION (1u << 0)
#define USBHUB_STATUS_ENABLE (1u << 1)
#define USBHUB_STATUS_RESET (1u << 4)
#define USBHUB_STATUS_POWER (1u << 8)
#define USBHUB_STATUS_LOW_SPEED (1u << 9)
#define USBHUB_STATUS_HIGH_SPEED (1u << 10)
#define USBHUB_CHANGE_CONNECTION (1u << 0)
#define USBHUB_CHANGE_RESET (1u << 4)

/* Port features (USB 2.0, table 11-17). */
#define USBHUB_FEATURE_PORT_RESET 4u
#define USBHUB_FEATURE_PORT_POWER 8u
#define USBHUB_FEATURE_C_PORT_CONNECTION 16u
#define USBHUB_FEATURE_C_PORT_RESET 20u

struct usbhub_descriptor {
    uint8_t ports;        /* bNbrPorts, at most USBHUB_PORTS_MAX kept */
    uint32_t power_on_ms; /* bPwrOn2PwrGood, in milliseconds */
    uint8_t think_time;   /* the TT think time, wHubCharacteristics bits 5-6; 0 for a SuperSpeed hub */
    bool super;           /* a SuperSpeed hub's descriptor (type 0x2a): no translator, its own port status bits */
};

/* The descriptor types to ask a hub for: a SuperSpeed hub answers only the second. */
#define USBHUB_DESCRIPTOR 0x29u
#define USBHUB_DESCRIPTOR_SUPER 0x2au
#define USBHUB_REQUEST_SET_DEPTH 12u /* SuperSpeed hubs: how many hubs are above it */
#define USBHUB_FEATURE_C_PORT_LINK_STATE 25u
#define USBHUB_FEATURE_C_BH_PORT_RESET 29u
#define USBHUB_SUPER_LINK_MASK (0xfu << 5) /* a SuperSpeed port's link state: 0 is U0, running */

/* A hub descriptor (type 0x29), `len` bytes. False when it is not one: too
 * short, the wrong type, a length past `len`, or no port. More ports than a
 * route nibble can name are cut to USBHUB_PORTS_MAX. */
bool usbhub_parse(const uint8_t *bytes, uint32_t len, struct usbhub_descriptor *out);

/* The route string of a device on `port` of a hub whose own route is
 * `hub_route` and which sits `hub_tier` hubs below the root hub (0: on a root
 * port). False when it cannot be named: a port of 0 or past 15, or a tier past
 * the string's five nibbles. */
bool usbhub_route(uint32_t hub_route, uint32_t hub_tier, uint32_t port, uint32_t *route);

/* The xHCI speed ID of what a hub port reports: 2 low, 3 high, 1 full. */
uint32_t usbhub_speed(uint32_t port_status);

/* Whether a device at `speed` behind a hub at `hub_speed` is reached through
 * the hub's transaction translator: low or full speed behind high speed. */
bool usbhub_needs_tt(uint32_t hub_speed, uint32_t speed);

#endif
