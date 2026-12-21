/* hotplug — whether a monitor is there, from a line read again and again.
 *
 * Pure, so it is host-tested. HDMI's hot-plug line bounces while a plug goes
 * in or comes out, and a monitor pulls it low for a moment when it wakes or
 * changes input. A change is taken only when HOTPLUG_STREAK readings in a row
 * agree on it, so the display is never started and stopped by a bounce.
 */
#ifndef MINIKERN_CORE_HOTPLUG_H
#define MINIKERN_CORE_HOTPLUG_H

#include <stdbool.h>
#include <stdint.h>

/* Readings in a row that must agree on a change: at one reading every
 * 100 ms (the display's refresh beat), 0.3 s. */
#define HOTPLUG_STREAK 3u

/* What the watcher believes, and how many readings in a row disagree. */
struct hotplug {
    bool present;
    uint8_t against;
};

enum hotplug_change {
    HOTPLUG_SAME,
    HOTPLUG_PLUGGED,
    HOTPLUG_UNPLUGGED,
};

/* Starts believing `present`, as the boot read it. */
void hotplug_init(struct hotplug *h, bool present);

/* One reading of the line. A change when it is the HOTPLUG_STREAK-th in a
 * row to disagree with what was believed; a reading that agrees forgets the
 * disagreements before it. */
enum hotplug_change hotplug_step(struct hotplug *h, bool level);

#endif
