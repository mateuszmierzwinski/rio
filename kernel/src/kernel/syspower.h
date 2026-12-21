/* syspower — Linux's `/sys/power` for hibernation (plan S1.7):
 *
 *   /sys/power/state   reads "disk"; root writing "disk" hibernates now, and
 *                      the write returns once the machine is back (restored,
 *                      or carried on in "test"), or with why not
 *   /sys/power/disk    what follows the image: "[shutdown] reboot test", the
 *                      chosen one in brackets; root writes one of them
 *
 * The hibernation runs in a kernel thread of its own, because the writer's
 * thread is in the middle of a call and could never be frozen; it waits,
 * holding nothing, which the freezer counts as frozen. */
#ifndef MINIKERN_KERNEL_SYSPOWER_H
#define MINIKERN_KERNEL_SYSPOWER_H

/* Registers both files. Before anything can open them. */
void syspower_install(void);

#endif
