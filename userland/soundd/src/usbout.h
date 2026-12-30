/* usbout — which /dev/pcm a USB sound device is now (plan K10.2).
 *
 * A USB sound device's number depends on what else is plugged in (a webcam
 * found first moves a sound card from /dev/pcm1 to /dev/pcm2), so the server
 * is told the device by its vendor and product ids (-u 041e:3232) and asks
 * the kernel's list (/proc/usbaudio) where that device is at the moment.
 * Pure: the list is text somebody else wrote. */
#ifndef SOUNDD_USBOUT_H
#define SOUNDD_USBOUT_H

#include <stdbool.h>
#include <stddef.h>

#define USBOUT_LIST "/proc/usbaudio"
#define USBOUT_DEVICE 16u /* "/dev/pcm2" and its NUL, with room */

/* The playback device (`/dev/pcm` and a digit) the list gives the ids
 * `ids` ("vvvv:pppp"), into `device`. False when the list is NULL, has no
 * such device, or names something that is not a playback device. */
bool usbout_device_of(const char *list, const char *ids, char device[USBOUT_DEVICE]);

#endif
