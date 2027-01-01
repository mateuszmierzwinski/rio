/* usbwifi — a Wi-Fi adapter on the USB, as /dev/wifi (plan K10.6; the
 * words read and written are core/wifiusb.h's).
 *
 * The transport and nothing else: a program (wifid) uploads the adapter's
 * firmware, scans, joins and does the key handshake through it. One holder.
 * A read gives one whole packet; with none waiting it waits, or answers
 * "again" when the device was opened non-blocking; the device polls
 * readable. A holder that comes while an adapter is there is told so first.
 *
 * Once the program has joined a network it says so (core/wifiusb.h: "the
 * link is up") and the adapter carries the kernel's network: frames out go
 * through a queue a thread of the kernel's empties, frames in go to the
 * network stack, and only messages and the key handshake's frames still
 * reach the program. When the program lets the device go, or says the link
 * is down, or the adapter goes, the network is the wired card's again. */
#ifndef MINIKERN_KERNEL_USBWIFI_H
#define MINIKERN_KERNEL_USBWIFI_H

#include <stdint.h>

#include "core/ports.h"
#include "kernel/chardev.h"

#define USBWIFI_PATH "/dev/wifi"

/* How the adapter's link becomes the network (the kernel's net module, told
 * where the kernel is put together). `up` is called when the program says
 * the link is joined: it is given the adapter's address, the port frames
 * are sent through and whether the computer's set address is to stay, and
 * gives the sink received frames go to.
 * `serve` is called instead when the program says the adapter is an access
 * point (plan K11.6): the interface then carries a network of this
 * computer's own and asks nobody for an address. NULL: no access point.
 * `down` when the link, or the access point, is gone. */
struct usbwifi_network {
    struct frame_sink (*up)(const uint8_t mac[6], const struct netdev_port *port, bool keep_address);
    void (*down)(void);
    struct frame_sink (*serve)(const uint8_t mac[6], const struct netdev_port *port);
};

/* /dev/wifi made, and the thread that sends the network's frames started. Once. */
int usbwifi_install_with(const struct device_owner *owner, const struct usbwifi_network *network);


/* A report from a listened-to pipe, as `xhci_poll` hands it: taken when the
 * pipe is the adapter's. */
void usbwifi_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length);

/* Device `device` taken if it is a Wi-Fi adapter known here and none is
 * held: KERR_OK, KERR_NOENT for another device, KERR_BUSY for a second
 * adapter, or what went wrong. */
int usbwifi_attach(uint32_t device);

/* Device `device` was pulled out: KERR_OK when it was the adapter. */
int usbwifi_gone(uint32_t device);

/* /proc/usbwifi: whether there is an adapter, and what has passed. */
uint32_t usbwifi_text(char *out, uint32_t room);

#endif
