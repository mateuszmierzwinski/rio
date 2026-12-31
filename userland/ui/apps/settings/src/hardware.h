/* hardware — what System Settings' Hardware view lists (plan E4.36): every
 * device of this computer by kind, as a device manager does, made of what
 * the kernel says in /proc and of the device files in /dev. A heading for
 * each kind with something in it, its devices under it. Pure: the texts
 * are handed in, so it is tested on a build machine with a board's files. */
#ifndef RIO_SETTINGS_HARDWARE_H
#define RIO_SETTINGS_HARDWARE_H

#include <stdbool.h>
#include <stdint.h>

#define HW_LINES 72u
#define HW_LINE 96u

struct hw_line {
    char text[HW_LINE];
    bool heading; /* a kind's name; the lines after it are its devices */
};

/* The files' texts ("" for one that is not there) and the names in /dev,
 * a space between each. */
struct hw_sources {
    const char *cpuinfo, *meminfo, *display, *disks, *netdev, *usb, *sensors, *devices;
};

/* The list into out (room HW_LINES); how many lines. */
uint32_t hardware_list(const struct hw_sources *s, struct hw_line *out);

/* How many devices (lines that are no heading) the list has. */
uint32_t hardware_count(const struct hw_line *lines, uint32_t n);

#endif
