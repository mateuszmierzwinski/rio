/* hibresume — a hibernation image found at boot, checked, and restored
 * (plan S1.5, docs/power/hibernate-plan.md §2.3).
 *
 * Called once, after the root volume is mounted and before anything writes
 * it, swap included:
 *
 *   1. the header held against this kernel (build), this machine (RAM) and
 *      this volume (UUID, log position): a refused image is said, cleared,
 *      and the boot goes on;
 *   2. the frame and CRC tables checked; every page read into a frame that
 *      is free now and that no saved page goes to, each chunk's CRC checked;
 *   3. the plan and the trampoline put in such frames too;
 *   4. the header cleared on the disk — from here a failure is a normal next
 *      boot over a clean disk, never a loop;
 *   5. the devices this boot started quieted, and the saved hart started at
 *      the trampoline (arch/riscv/hibtramp.h), through a relay hart when it
 *      is this one. This hart then stops; it never comes back.
 */
#ifndef MINIKERN_KERNEL_HIBRESUME_H
#define MINIKERN_KERNEL_HIBRESUME_H

#include <stdint.h>

struct hibresume_ports {
    void (*quiesce)(void);                /* what this boot started: off, before the handoff */
    uint64_t (*relay_hart)(uint64_t not); /* another hart's id, UINT64_MAX for none */
};

/* Restores the image at `path`: returns only when there is none, or it was
 * refused (and then cleared). */
void hibresume_try(const char *path, const struct hibresume_ports *ports);

/* `minikern.noresume`: the image at `path` forgotten, the boot normal. */
void hibresume_forget(const char *path);

#endif
