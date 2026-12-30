/* usbout: a USB sound device found in the kernel's list by its ids, wherever it is numbered. */
#include "usbout.h"

#include <string.h>

#include "check.h"

static const char LIST[] = "present: yes\ndevices: 3\n"
                           "device: /dev/mic1\nids: 046d:085c\nname: C922 Pro Stream Webcam\n"
                           "device: /dev/pcm2\nids: 041e:3232\nname: SB X-Fi\nendpoint: 01\n"
                           "device: /dev/mic2\nids: 041e:3232\nname: SB X-Fi\n"
                           "device: /dev/pcm3\nids: 0d8c:0012\nname: -\n";

int main(void) {
    char d[USBOUT_DEVICE];
    CHECK(usbout_device_of(LIST, "041e:3232", d) && strcmp(d, "/dev/pcm2") == 0); /* its output, not its microphone */
    CHECK(usbout_device_of(LIST, "0d8c:0012", d) && strcmp(d, "/dev/pcm3") == 0);
    CHECK(!usbout_device_of(LIST, "046d:085c", d) && d[0] == '\0'); /* a webcam: it only records */
    CHECK(!usbout_device_of(LIST, "041e:323", d));  /* a part of the ids is not the ids */
    CHECK(!usbout_device_of(LIST, "", d) && !usbout_device_of(LIST, NULL, d) && !usbout_device_of(NULL, "041e:3232", d));
    CHECK(!usbout_device_of("device: /dev/pcm22\nids: 041e:3232\n", "041e:3232", d)); /* not a digit alone */
    CHECK(!usbout_device_of("device: /etc/passwd\nids: 041e:3232\n", "041e:3232", d));
    CHECK(!usbout_device_of("device: /dev/pcm2\nids: 041e:3232", "041e:3232", d)); /* cut before the line's end */
    return check_failures == 0 ? 0 : 1;
}
