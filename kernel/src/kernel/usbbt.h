/* usbbt — a Bluetooth controller on the USB, as /dev/bluetooth (plan K10.5).
 *
 * The kernel's part of Bluetooth is the transport and nothing else: the
 * Bluetooth specification's USB transport (Core, Vol 4 Part B). Commands
 * go to the dongle by control transfer, its events come on an interrupt
 * endpoint and data goes and comes on a bulk pair. The stack itself (the
 * controller's set-up, pairing, L2CAP and everything above) is a program's,
 * written from the specification (Matt, 2026-12-28: a stack of our own, not
 * a port of BlueZ).
 *
 * The device has one holder. A read gives one whole packet, led by a
 * byte that says what it is (4 an event, 2 data: the numbers of the
 * specification's UART transport). With none waiting a read waits for one,
 * for as long as the controller is silent; a program with deadlines opens
 * the device non-blocking (the read then answers "again" at once) and
 * polls, as bluetoothd does. The device polls readable. A write is one whole packet led the same way
 * (1 a command, 2 data). KERR_NODEV once the dongle is pulled out.
 *
 * Every byte from the dongle is checked before it is believed
 * (core/hcistream). */
#ifndef MINIKERN_KERNEL_USBBT_H
#define MINIKERN_KERNEL_USBBT_H

#include <stdint.h>

#include "kernel/chardev.h"

#define USBBT_PATH "/dev/bluetooth"

/* /dev/bluetooth made. Once. */
int usbbt_install(const struct device_owner *owner);

/* A report from a listened-to pipe that is no keyboard's or mouse's, as
 * `xhci_poll` hands it: taken when the pipe is one of the dongle's two, let
 * go by otherwise. Whoever takes the controller's events calls this (the
 * usbhid thread, told so where the kernel is put together). */
void usbbt_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length);

/* Device `device` taken if it is a Bluetooth controller and none is held:
 * KERR_OK, KERR_NOENT for another kind of device, KERR_BUSY for a second
 * dongle, or what went wrong. */
int usbbt_attach(uint32_t device);

/* Device `device` was pulled out: KERR_OK when it was the dongle. */
int usbbt_gone(uint32_t device);

/* /proc/usbbt: whether there is a dongle, and what has passed. */
uint32_t usbbt_text(char *out, uint32_t room);

#endif
