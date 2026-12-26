/* vpudev — the kernel's half of the video unit (drivers/vpu_jh7110.h): its
 * firmware read from the disk into memory the unit can see, started, and
 * asked who it is. `/proc/vpu`:
 *
 *   echo on > /proc/vpu      power, clocks, resets (the unit answers its code)
 *   echo boot > /proc/vpu    that, then the firmware loaded and started
 *   cat /proc/vpu            what the unit and its firmware answered
 *
 * Nothing here runs at boot: what hangs the bus must not stop the board. */
#ifndef MINIKERN_KERNEL_VPUDEV_H
#define MINIKERN_KERNEL_VPUDEV_H

#include <stdint.h>

#include "core/fdt.h"

/* What the started firmware said of itself. */
struct vpu_firmware {
    int rc;            /* KERR_NODEV: not started yet */
    uint32_t fail;     /* the unit's reason, when it refused */
    uint32_t version;  /* the firmware's revision */
    uint32_t product_name, product_version, customer;
    uint32_t std_def0, std_def1, features;
    uint32_t took_ms;  /* from the start command to "not busy" */
};

/* Registers `/proc/vpu` and remembers the tree. Once, from the composition root. */
void vpudev_install(const struct fdt *fdt);

/* The unit on and its firmware running; KERR_OK when it already was. */
int vpudev_boot(void);

void vpudev_firmware(struct vpu_firmware *out);

#endif
