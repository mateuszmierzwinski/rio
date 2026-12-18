/* xfsboot — mounting an XFS volume at boot, repairing it first when it
 * asks (ROADMAP §3 R6).
 *
 * The kernel sets `NEEDSREPAIR` on disk when it meets a corrupt inode at
 * run time (R1), and a filesystem carrying the flag refuses a normal mount.
 * A board with no console and no Linux cannot be repaired by hand, so the
 * boot does it: the volume is mounted for repair, `xfs_repair` runs over an
 * arena taken from the heap, its report goes to the console and the kernel
 * log, and the volume is then mounted normally. What the boot does is set by
 * `minikern.xfs_repair` (on the command line or in `/boot/cmdline.txt`):
 *
 *   (absent)  repair only a volume flagged `NEEDSREPAIR`
 *   =1        repair every XFS volume mounted at boot, flagged or not
 *   =check    report only, write nothing; a flagged volume is then mounted
 *             read-only (and says so), an unflagged one read-write as ever
 *   =off      never repair; a flagged volume is mounted read-only
 *
 * A repair that refuses (a damaged group header, no reverse map, ...) leaves
 * the volume mounted read-only, with the reason printed. Every outcome
 * mounts the volume when its structures can be read at all: a machine that
 * reads its disk read-only is better than one that cannot boot. */
#ifndef KERNEL_XFSBOOT_H
#define KERNEL_XFSBOOT_H

#include <stdbool.h>
#include <stdint.h>

#include "core/xfs/xfs.h" /* enum xfs_boot_repair */

struct bcache;

/* What every boot mount does from now on; set by the composition root
 * once it has read the options. */
void xfsboot_set_repair(enum xfs_boot_repair mode);

/* What a mounted XFS volume owns beside its `struct xfs` (L1): its lock and
 * its scratch, both kept for the holder's next mount (xfsboot.c says why). */
struct xfsboot_volume {
    struct rwlock lock;
    bool lock_ready;
    void *scratch;
};

/* Gives `fs` `own`'s lock and scratch, making them the first time.
 * KERR_NOMEM when the scratch cannot be had. */
int xfsboot_give_own(struct xfs *fs, struct xfsboot_volume *own);

/* Mounts the filesystem on `cache` into `fs` as the policy says; `what`
 * names it in the report ("the root", a mount point); `clock`, when not NULL,
 * is installed after every mount it makes. Whatever `xfs_mount`
 * answers when the volume cannot be mounted at all. Gives `fs` `own`'s lock
 * and scratch and holds the lock exclusive for the mount (and any repair). */
int xfsboot_mount(struct xfs *fs, struct xfsboot_volume *own, struct bcache *cache,
                  const char *what, const struct xfs_clock *clock);

/* A plain mount — `mount(2)` — under the same lock. */
int xfsboot_mount_plain(struct xfs *fs, struct xfsboot_volume *own, struct bcache *cache);

/* The live check (L2, `xfs_check_live`) over the boot repair's arena: the
 * same run `minikern.xfs_repair=check` makes, on a mounted volume, writing
 * nothing. */
int xfsboot_check_live(struct xfs *fs, const char *what, struct xfs_repair_report *r);

/* The live repair (L3, `xfs_repair_live`) over the same arena: the boot
 * repair's run on a mounted volume in use, reads served throughout. */
int xfsboot_repair_live(struct xfs *fs, const char *what, struct xfs_repair_report *r);

/* How many checks or repairs ran this boot — whether there is a report
 * worth keeping somewhere other than the root (`/boot`). */
uint32_t xfsboot_runs(void);

#endif
