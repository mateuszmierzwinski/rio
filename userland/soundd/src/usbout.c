/* usbout — see usbout.h. */
#include "usbout.h"

#include <string.h>

#define DEVICE_LINE "device: "
#define IDS_LINE "ids: "
#define STEM "/dev/pcm"

/* Whether the line at `at` is "device: /dev/pcm<digit>"; the path into `device`. */
static bool playback_line(const char *at, char device[USBOUT_DEVICE]) {
    size_t head = strlen(DEVICE_LINE), stem = strlen(STEM), n;
    if (strncmp(at, DEVICE_LINE, head) != 0) {
        return false;
    }
    n = strcspn(at + head, "\n");
    if (n != stem + 1u || strncmp(at + head, STEM, stem) != 0 || at[head + stem] < '0' || at[head + stem] > '9') {
        return false;
    }
    memcpy(device, at + head, n);
    device[n] = '\0';
    return true;
}

bool usbout_device_of(const char *list, const char *ids, char device[USBOUT_DEVICE]) {
    size_t wanted = ids != NULL ? strlen(ids) : 0;
    for (const char *at = list; at != NULL && wanted != 0; at = strchr(at, '\n')) {
        const char *next;
        at += at != list ? 1 : 0;
        next = strchr(at, '\n');
        if (playback_line(at, device) && next != NULL && strncmp(next + 1, IDS_LINE, strlen(IDS_LINE)) == 0 &&
            strncmp(next + 1 + strlen(IDS_LINE), ids, wanted) == 0 && next[1 + strlen(IDS_LINE) + wanted] == '\n') {
            return true;
        }
    }
    device[0] = '\0';
    return false;
}
