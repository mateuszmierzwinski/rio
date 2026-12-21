/* displaypause — the programs on the display pause while the monitor is
 * away (E2.13, display-plan.md §10.1 and §10.3).
 *
 * When the monitor goes, every live process labelled `display` or
 * `desktop` (kernel/labels.h) at that moment is paused through the
 * scheduler's per-process freeze: invisible to its parent, no SIGCHLD, no
 * `wait` report. A reader (vncd) and every other program go on. When it
 * comes back, those processes are let go and sent SIGWINCH, to redraw; their
 * clocks are not rewound. Runs with the kernel lock, from the display's beat.
 */
#ifndef MINIKERN_KERNEL_DISPLAYPAUSE_H
#define MINIKERN_KERNEL_DISPLAYPAUSE_H

#include <stdbool.h>
#include <stdint.h>

/* The display's listener: false when the monitor went, true when it came. */
void displaypause_monitor(bool present);

/* For the test writer: what pretends a plug or an unplug (the display's). */
void displaypause_set_pretend(int (*pretend)(bool present));

/* A write to /proc/display by root: "unplug" or "plug" (one trailing
 * newline allowed), through the pretend port. Returns n, KERR_PERM for
 * anybody else, KERR_INVAL for other words. */
int32_t displaypause_write(const char *text, uint32_t n);

/* `/proc/displaypause`: whether programs are paused, the pids, and how many
 * pauses and resumes there have been. */
uint32_t displaypause_status(char *out, uint32_t room);

#endif
