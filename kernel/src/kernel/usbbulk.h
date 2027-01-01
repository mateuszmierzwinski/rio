/* usbbulk — a phone or a camera in a program's hands, over its bulk
 * endpoints (plan K10.4; Matt, 2026-12-28: "support of MTP devices and
 * android devices (adb, fastboot), support of iPhones picture transfers").
 *
 * The kernel's part is the transport and nothing else, as for pads
 * (kernel/usbraw.h): /dev/usbbulk takes control requests and transfers on
 * one pair of bulk endpoints of a device, each waited for, and the program
 * knows what the bytes mean (core/usbraw.h has the requests). One holder,
 * and only devices the kernel drives nothing of: a disk, a sound card, a
 * keyboard, the Wi-Fi adapter and the Bluetooth dongle are not given. */
#ifndef MINIKERN_KERNEL_USBBULK_H
#define MINIKERN_KERNEL_USBBULK_H

#include <stdint.h>

#include "kernel/chardev.h"

#define USBBULK_PATH "/dev/usbbulk"
#define USBBULK_DEVICES 4u /* devices with their endpoints open at once */

/* The node made; KERR_OK or what the registration answers. */
int usbbulk_install(const struct device_owner *owner);

/* A device came that no driver of the kernel's took: remembered as one a
 * program may hold when its interfaces are of the kinds allowed. */
void usbbulk_came(uint32_t device);

/* A device went: forgotten, its endpoints with it. KERR_OK when it was
 * known here, KERR_NOENT otherwise. */
int usbbulk_gone(uint32_t device);

/* /proc/usbbulk: the holder, the devices that may be held, the counts. */
uint32_t usbbulk_text(char *out, uint32_t room);

#endif
