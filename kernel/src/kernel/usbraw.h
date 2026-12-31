/* usbraw — /dev/usbraw: a USB device the kernel has no driver for, held by
 * a program (plan K10.13; the words written and read are core/usbraw.h's).
 *
 * One holder at a time (root's: the pad service). A read gives one whole
 * packet; with none waiting it waits, or answers "again" when the device
 * was opened non-blocking; the device polls readable. A write is one whole
 * request. The endpoints listened to stay so until their device is pulled
 * out; a holder that comes later asks again and is given the same ones. */
#ifndef MINIKERN_KERNEL_USBRAW_H
#define MINIKERN_KERNEL_USBRAW_H

#include <stdint.h>

#include "kernel/chardev.h"

#define USBRAW_PATH "/dev/usbraw"
#define USBRAW_PIPES 4u /* endpoints listened to at once: four pads */

/* /dev/usbraw made. Once. */
int usbraw_install(const struct device_owner *owner);

/* A report from a listened-to pipe that is nobody else's, as `xhci_poll`
 * hands it: kept for the holder when the pipe is one of these. */
void usbraw_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length);

/* Device `device` was found, at boot or plugged in: one a program may hold
 * is configured and its first interrupt IN endpoint listened to now, since
 * some stop answering when left alone. Any other is left alone. */
void usbraw_came(uint32_t device);

/* Device `device` was pulled out: its endpoints are forgotten and the
 * holder is told. KERR_OK when it was listened to. */
int usbraw_gone(uint32_t device);

/* /proc/usbraw: who holds it, what is listened to, what has passed. */
uint32_t usbraw_text(char *out, uint32_t room);

#endif
