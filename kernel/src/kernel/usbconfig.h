/* usbconfig — a USB device's configuration descriptor as hexadecimal text,
 * for whoever writes a driver (`/proc/usbconfig`, root's).
 *
 * Written: "<device> <offset>", the device's number in `/proc/usb` and the
 * byte to start at. Read: up to USBCONFIG_STEP bytes from there, sixteen a
 * line, each line starting with its offset; nothing past the end. A
 * webcam's configuration is over 2,000 bytes, more than one read gives,
 * which is why there is an offset. */
#ifndef MINIKERN_KERNEL_USBCONFIG_H
#define MINIKERN_KERNEL_USBCONFIG_H

#include <stdint.h>

#define USBCONFIG_STEP 512u
#define USBCONFIG_ROOM 4096u /* the most of a configuration that is read: a control transfer's page */

/* Device `device`'s configuration descriptor read into `buf` (USBCONFIG_ROOM
 * bytes of room), whole or as much as fits: its length, 0 when the device
 * would not give it. The one reading every class driver uses: the first 9
 * bytes say how long it is, then it is read again at that length; the first
 * request is made twice if need be. */
uint32_t usbconfig_read(uint32_t device, uint8_t *buf);

/* "<device> <offset>" taken: the bytes written, or KERR_INVAL. */
int32_t usbconfig_ask(const char *text, uint32_t n);

uint32_t usbconfig_text(char *out, uint32_t room);

#endif
