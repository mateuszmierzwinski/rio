/* hciprobe — the Bluetooth controller asked who it is and what it hears,
 * through /dev/bluetooth alone (plan K10.5).
 *
 * The first test of the kernel's transport, with no stack above it: each
 * command of the Bluetooth specification's (Core, Vol 4 Part E) is sent as
 * one packet and its Command Complete waited for. Then the air is listened
 * to for a few seconds, for low-energy advertisers and for classic devices
 * that can be found.
 *
 *   hciprobe [seconds to listen, 5 without]
 *
 * Other people's devices answer too, so no address is printed whole: the
 * controller's own shows its maker's half, and what is heard is counted. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEVICE "/dev/bluetooth"
#define COMMAND 1
#define EVENT 4
#define EVENT_COMMAND_COMPLETE 0x0e
#define EVENT_COMMAND_STATUS 0x0f
#define EVENT_INQUIRY_RESULT 0x02
#define EVENT_INQUIRY_RESULT_RSSI 0x22
#define EVENT_EXTENDED_INQUIRY_RESULT 0x2f
#define EVENT_INQUIRY_COMPLETE 0x01
#define EVENT_LE_META 0x3e
#define LE_ADVERTISING_REPORT 0x02

#define OP_RESET 0x0c03
#define OP_READ_LOCAL_VERSION 0x1001
#define OP_READ_SUPPORTED_COMMANDS 0x1002
#define OP_READ_BUFFER_SIZE 0x1005
#define OP_READ_ADDRESS 0x1009
#define OP_LE_READ_BUFFER_SIZE 0x2002
#define OP_SET_EVENT_MASK 0x0c01
#define OP_LE_SET_EVENT_MASK 0x2001
#define OP_LE_SET_SCAN_PARAMETERS 0x200b
#define OP_LE_SET_SCAN_ENABLE 0x200c
#define OP_INQUIRY 0x0401

#define HEARD_MAX 256

static int fd;
static uint8_t heard[HEARD_MAX][6];
static unsigned heard_count, reports, found;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* One packet within `ms`: its length (the kind byte first), 0 for none in time, -1 for a dead device. */
static int next_packet(uint8_t *packet, size_t room, int ms) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    for (double until = now() + ms / 1000.0; now() < until;) {
        long n = read(fd, packet, room);
        if (n > 0) {
            return (int)n;
        }
        if (n < 0 && errno != EAGAIN) {
            return -1;
        }
        (void)poll(&p, 1, 50);
    }
    return 0;
}

static void remember(const uint8_t *address) {
    for (unsigned i = 0; i < heard_count; i++) {
        if (memcmp(heard[i], address, 6) == 0) {
            return;
        }
    }
    if (heard_count < HEARD_MAX) {
        memcpy(heard[heard_count++], address, 6);
    }
}

/* What is heard while listening: advertisers counted by address, classic devices by result. */
static void note_what_is_heard(const uint8_t *e, int n) {
    if (e[1] == EVENT_LE_META && n >= 14 && e[3] == LE_ADVERTISING_REPORT) {
        reports++;
        remember(e + 7); /* the first report's address: after the count, the event type and the address type */
    } else if (e[1] == EVENT_INQUIRY_RESULT || e[1] == EVENT_INQUIRY_RESULT_RSSI || e[1] == EVENT_EXTENDED_INQUIRY_RESULT) {
        found++;
    }
}

/* The command sent and its Command Complete waited for: the parameters after the status into `back`
 * (up to `room`), their count returned; -1 when the controller did not answer or said no. */
static int command(uint16_t op, const uint8_t *params, uint8_t n, uint8_t *back, int room) {
    uint8_t packet[4 + 255] = {COMMAND, (uint8_t)op, (uint8_t)(op >> 8), n}, e[1 + 2 + 255];
    memcpy(packet + 4, params, n);
    if (write(fd, packet, 4u + n) != 4 + n) {
        fprintf(stderr, "hciprobe: command %04x: %s\n", op, strerror(errno));
        return -1;
    }
    for (double until = now() + 2.0; now() < until;) {
        int got = next_packet(e, sizeof e, 200);
        if (got < 0) {
            return -1;
        }
        if (got >= 7 && e[0] == EVENT && e[1] == EVENT_COMMAND_COMPLETE && (e[4] | e[5] << 8) == op) {
            int more = got - 7 < room ? got - 7 : room;
            memcpy(back, e + 7, (size_t)more);
            if (e[6] != 0) {
                fprintf(stderr, "hciprobe: command %04x: the controller says %02x\n", op, e[6]);
            }
            return e[6] == 0 ? more : -1;
        }
        if (got >= 7 && e[0] == EVENT && e[1] == EVENT_COMMAND_STATUS && (e[5] | e[6] << 8) == op) {
            return e[3] == 0 ? 0 : -1;
        }
        if (got > 0) {
            note_what_is_heard(e, got);
        }
    }
    fprintf(stderr, "hciprobe: command %04x: no answer in two seconds\n", op);
    return -1;
}

/* The controller's list of the commands it knows: 64 bytes, an event four times longer than the
 * events endpoint's packet, so this also checks that a long event comes whole. */
static void say_how_many_commands(void) {
    uint8_t list[64];
    unsigned known = 0;
    int got = command(OP_READ_SUPPORTED_COMMANDS, NULL, 0, list, sizeof list);
    for (int i = 0; i < got; i++) {
        known += (unsigned)__builtin_popcount(list[i]);
    }
    printf("commands it knows: %u (a reply of %d bytes)\n", known, got);
}

static bool who_it_is(void) {
    uint8_t v[16], a[8], b[16];
    if (command(OP_RESET, NULL, 0, v, sizeof v) < 0 || command(OP_READ_LOCAL_VERSION, NULL, 0, v, sizeof v) < 8 ||
        command(OP_READ_ADDRESS, NULL, 0, a, sizeof a) < 6) {
        return false;
    }
    printf("controller: HCI version %u revision %04x, LMP version %u subversion %04x, maker %04x\n", v[0], v[1] | v[2] << 8, v[3],
           v[6] | v[7] << 8, v[4] | v[5] << 8);
    printf("address: %02x:%02x:%02x:..:..:.. (the maker's half)\n", a[5], a[4], a[3]);
    if (command(OP_READ_BUFFER_SIZE, NULL, 0, b, sizeof b) >= 7) {
        printf("classic data: packets of %u bytes, %u at a time\n", b[0] | b[1] << 8, b[3] | b[4] << 8);
    }
    if (command(OP_LE_READ_BUFFER_SIZE, NULL, 0, b, sizeof b) >= 3) {
        printf("low-energy data: packets of %u bytes, %u at a time\n", b[0] | b[1] << 8, b[2]);
    }
    say_how_many_commands();
    return true;
}

static bool start_listening(int seconds) {
    static const uint8_t every_event[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x3f};
    static const uint8_t le_events[8] = {0x1f, 0, 0, 0, 0, 0, 0, 0};
    static const uint8_t scan[7] = {0x00, 0x10, 0x00, 0x10, 0x00, 0x00, 0x00}; /* passive, 10 ms of every 10, our public address, anyone */
    static const uint8_t on[2] = {1, 0};                                       /* scanning, every report (repeats too) */
    uint8_t inquiry[5] = {0x33, 0x8b, 0x9e, 0, 0}, back[8];                    /* the general inquiry code */
    bool le;
    inquiry[3] = (uint8_t)((seconds * 100 + 127) / 128); /* in units of 1.28 s */
    (void)command(OP_SET_EVENT_MASK, every_event, sizeof every_event, back, sizeof back);
    le = command(OP_LE_SET_EVENT_MASK, le_events, sizeof le_events, back, sizeof back) >= 0 &&
         command(OP_LE_SET_SCAN_PARAMETERS, scan, sizeof scan, back, sizeof back) >= 0 &&
         command(OP_LE_SET_SCAN_ENABLE, on, sizeof on, back, sizeof back) >= 0;
    printf("low-energy scan: %s\n", le ? "started" : "refused");
    printf("classic inquiry: %s\n", command(OP_INQUIRY, inquiry, sizeof inquiry, back, sizeof back) >= 0 ? "started" : "refused");
    return le;
}

int main(int argc, char **argv) {
    static const uint8_t off[2] = {0, 0};
    int seconds = argc > 1 ? atoi(argv[1]) : 5;
    uint8_t e[1 + 4 + 1021], back[8];
    fd = open(DEVICE, O_RDWR | O_CLOEXEC | O_NONBLOCK); /* a read with nothing waiting answers at once; poll does the waiting */
    if (fd < 0) {
        fprintf(stderr, "hciprobe: %s: %s\n", DEVICE, strerror(errno));
        return 1;
    }
    if (seconds < 1 || seconds > 60 || !who_it_is()) {
        return 1;
    }
    (void)start_listening(seconds);
    for (double until = now() + seconds; now() < until;) {
        int got = next_packet(e, sizeof e, 200);
        if (got < 0) {
            fprintf(stderr, "hciprobe: the controller is gone\n");
            return 1;
        }
        if (got > 0 && e[0] == EVENT) {
            note_what_is_heard(e, got);
        }
    }
    (void)command(OP_LE_SET_SCAN_ENABLE, off, sizeof off, back, sizeof back);
    printf("heard in %d s: %u low-energy advertisement(s) from %u device(s)%s; %u classic device(s) found\n", seconds, reports,
           heard_count, heard_count == HEARD_MAX ? " or more" : "", found);
    return 0;
}
