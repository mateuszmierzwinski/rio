/* hid_dev — /dev/hid itself: opened and read (see hid.h). */
#include <fcntl.h>
#include <unistd.h>

#include "hid.h"

#define READS_MAX 16u /* reads of 16 records a frame: 256, the kernel's queue */

int hid_open(void) {
    return open(HID_DEVICE, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

uint32_t hid_drain(int fd, struct hid_pointer *p, const struct input_handler *h) {
    struct hid_record r[16];
    uint32_t taken = 0;
    for (uint32_t i = 0; fd >= 0 && i < READS_MAX; i++) {
        ssize_t n = read(fd, r, sizeof r);
        if (n <= 0) {
            break; /* EAGAIN: nothing more this frame */
        }
        for (ssize_t k = 0; k < n / (ssize_t)sizeof r[0]; k++) {
            hid_apply(p, &r[k], h);
            taken++;
        }
    }
    return taken;
}
