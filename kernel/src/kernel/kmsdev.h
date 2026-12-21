/* kmsdev — the display card, /dev/dri/card1 (226:1) (plan E2.7,
 * docs/gpu/display-plan.md §4). The GPU stays card0 and renderD128.
 *
 * Every open is a client of its own with its client caps; the requests are
 * answered by core/kms.h from a snapshot of the display taken for each one.
 * It exists only while the display is (minikern.hdmi not off), 0660 for the
 * `video` group like /dev/fb0. Showing a program's own pictures (dumb
 * buffers, framebuffers, commits) is E2.8 and E2.9. */
#ifndef MINIKERN_KERNEL_KMSDEV_H
#define MINIKERN_KERNEL_KMSDEV_H

#include <stdbool.h>
#include <stdint.h>

#include "core/kms.h"
#include "kernel/kmscommit.h"

struct device_owner;

/* Makes the node, its /sys files and the commits' flip watcher, over the
 * display's ports (the composition root's: the display driver's). */
int kmsdev_install(const struct kms_display_ports *display, const struct device_owner *owner);

/* How many are open now. */
uint32_t kmsdev_clients(void);

/* Whether f is an open /dev/dri/card1: like /dev/fb0, what makes a process
 * `display` or `display-reader` (core/proclabels.h). */
bool kmsdev_owns(const void *f);

#endif
