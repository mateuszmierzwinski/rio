/* usbwifi — a Wi-Fi adapter on the USB, as /dev/wifi (plan K10.6; the
 * words read and written are core/wifiusb.h's).
 *
 * The transport and nothing else: a program (wifid) uploads the adapter's
 * firmware, scans, joins and does the key handshake through it. One holder.
 * A read gives one whole packet; with none waiting it waits, or answers
 * "again" when the device was opened non-blocking; the device polls
 * readable. A holder that comes while an adapter is there is told so first. */
#ifndef MINIKERN_KERNEL_USBWIFI_H
#define MINIKERN_KERNEL_USBWIFI_H

#include <stdint.h>

#include "kernel/chardev.h"

#define USBWIFI_PATH "/dev/wifi"

/* /dev/wifi made. Once. */
int usbwifi_install(const struct device_owner *owner);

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
