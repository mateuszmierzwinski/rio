/* rio-padd — the pad service (plan K10.13; Matt, 2026-12-30: "Pads can be
 * userspace if possible, loaded on demand").
 *
 * Holds the kernel's /dev/usbraw and sleeps in a read of it. The kernel
 * listens to a pad the moment it is plugged in, so the first report from a
 * device this service has not met is how it learns of one: it asks the
 * device for its configuration, and one that is an Xbox 360 pad or the first
 * Xbox's is given a
 * place in the pad area (protocol/pads.h), where the desktop reads what it
 * is doing. Only Xbox pads are known (Matt: "we should support only xbox
 * controllers only").
 *
 *   rio-padd [-v]      -v: every change printed, for whoever tests a pad */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "pads.h"
#include "padset.h"

#define USBRAW "/dev/usbraw"
#define USB_LIST "/proc/usb"
#define RAW_REPORT 1u
#define RAW_GONE 2u
#define RAW_ANSWER 3u
#define RAW_HEAD 3u
#define RAW_PACKET_MAX (RAW_HEAD + 256u)
#define CONFIG_ASKED 255u

struct service {
    int fd;
    bool wordy;
    struct pads_area *area;
    struct padset set;
    struct pad_state last[PADS_MAX];
    bool first_xbox[PADS_MAX]; /* the pad in this place is the first Xbox's: its report is laid out its own way */
};

/* A device's vendor and product from the kernel's list ("7 port 1.3.2 045e:028e full ..."). */
static bool who_is(uint32_t device, uint16_t *vendor, uint16_t *product) {
    char line[160];
    FILE *f = fopen(USB_LIST, "r");
    bool found = false;
    while (f != NULL && !found && fgets(line, sizeof line, f) != NULL) {
        unsigned n, v, p;
        if (sscanf(line, "%u port %*s %x:%x", &n, &v, &p) == 3 && n == device) {
            *vendor = (uint16_t)v, *product = (uint16_t)p;
            found = true;
        }
    }
    if (f != NULL) {
        fclose(f);
    }
    return found;
}

/* The device's configuration descriptor asked for and read: its bytes, 0
 * when the device would not say. Reports that come meanwhile are passed. */
static uint32_t ask_the_configuration(const struct service *s, uint32_t device, uint8_t *out) {
    const uint8_t ask[10] = {1, (uint8_t)device, 0x80, 0x06, 0x00, 0x02, 0, 0, CONFIG_ASKED, 0};
    uint8_t packet[RAW_PACKET_MAX];
    if (write(s->fd, ask, sizeof ask) != (ssize_t)sizeof ask) {
        return 0;
    }
    for (uint32_t tries = 0; tries < 4096u; tries++) {
        ssize_t n = read(s->fd, packet, sizeof packet);
        if (n < (ssize_t)RAW_HEAD) {
            return 0;
        }
        if (packet[0] == RAW_ANSWER && packet[1] == device) {
            memcpy(out, packet + RAW_HEAD, (size_t)n - RAW_HEAD);
            return packet[2] == 0 ? (uint32_t)n - RAW_HEAD : 0u;
        }
    }
    return 0;
}

/* A device met for the first time: a pad is given its place and named. */
static void meet(struct service *s, uint32_t device) {
    uint8_t config[CONFIG_ASKED + 1u];
    uint16_t vendor = 0, product = 0;
    char name[PAD_NAME_MAX];
    uint32_t n = ask_the_configuration(s, device, config);
    bool first_xbox = pads_is_xbox_original(config, n);
    int place = first_xbox || pads_is_xbox360(config, n) ? padset_add(&s->set, device) : -1;
    if (place < 0) {
        padset_refuse(&s->set, device);
        return;
    }
    (void)who_is(device, &vendor, &product);
    snprintf(name, sizeof name, "Xbox controller %d", place + 1);
    pads_put(s->area, (uint32_t)place, vendor, product, name);
    s->last[place] = (struct pad_state){0};
    s->first_xbox[place] = first_xbox;
    printf("rio-padd: device %u (%04x:%04x) is pad %d\n", device, vendor, product, place + 1);
}

/* A pad's report as a state, read the way its kind lays it out. */
static bool read_the_report(const struct service *s, int place, const uint8_t *bytes, uint32_t n, struct pad_state *now) {
    return s->first_xbox[place] ? pads_xbox_original_report(bytes, n, now) : pads_xbox360_report(bytes, n, now);
}

static void a_report(struct service *s, uint32_t device, const uint8_t *bytes, uint32_t n) {
    struct pad_state now;
    int place;
    if (padset_what(&s->set, device) == PADSET_UNKNOWN) {
        meet(s, device);
    }
    place = padset_place(&s->set, device);
    if (place < 0 || !read_the_report(s, place, bytes, n, &now) || memcmp(&now, &s->last[place], sizeof now) == 0) {
        return;
    }
    s->last[place] = now;
    pads_move(s->area, (uint32_t)place, &now);
    if (s->wordy) {
        printf("pad %d: buttons %04x triggers %3u %3u left %6d %6d right %6d %6d\n", place + 1, now.buttons,
               now.left_trigger, now.right_trigger, now.left_x, now.left_y, now.right_x, now.right_y);
    }
}

static void it_went(struct service *s, uint32_t device) {
    int place = padset_remove(&s->set, device);
    if (place >= 0) {
        pads_gone(s->area, (uint32_t)place);
        printf("rio-padd: pad %d was pulled out\n", place + 1);
    }
}

static int serve(struct service *s) {
    uint8_t packet[RAW_PACKET_MAX];
    for (;;) {
        ssize_t n = read(s->fd, packet, sizeof packet);
        if (n < (ssize_t)RAW_HEAD) {
            perror("rio-padd: " USBRAW);
            return 1;
        }
        if (packet[0] == RAW_REPORT) {
            a_report(s, packet[1], packet + RAW_HEAD, (uint32_t)n - RAW_HEAD);
        } else if (packet[0] == RAW_GONE) {
            it_went(s, packet[1]);
        }
    }
}

int main(int argc, char **argv) {
    static struct service s;
    s.wordy = argc > 1 && strcmp(argv[1], "-v") == 0;
    if (argc > 1 && !s.wordy) {
        fprintf(stderr, "usage: rio-padd [-v]\n  the pad service: game controllers read from " USBRAW
                        " and written to the pad area\n  -v  every change printed\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    s.fd = open(USBRAW, O_RDWR | O_CLOEXEC);
    s.area = pads_open(true);
    if (s.fd < 0 || s.area == NULL) {
        perror(s.fd < 0 ? "rio-padd: " USBRAW : "rio-padd: " PADS_DEVICE);
        return 1;
    }
    return serve(&s);
}
