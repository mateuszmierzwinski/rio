/* Boot-time mount with repair (R6): the policy in `xfsboot.h`, the
 * sequence in the core (`xfs_boot_mount`, xfs_repair_boot.c), and here the
 * kernel's side of it — the heap for the arena and the wall clock. */
#include "kernel/xfsboot.h"

#include "core/errno.h"
#include "core/xfs/xfs.h"
#include "kernel/irqwait.h"
#include "kernel/mem.h"
#include "kernel/wallclock.h"

/* Large requests take whole pages (`kheap`); the board has 8 GiB. */
static void *arena_alloc(void *self, uint64_t bytes) {
    (void)self;
    return bytes > 0xffffffffu ? NULL : kzalloc((uint32_t)bytes);
}

static void arena_release(void *self, void *p) {
    (void)self;
    kfree(p);
}

static struct xfs_boot_mount boot = {
    .mode = XFS_BOOT_REPAIR_AUTO,
    .arena = {.alloc = arena_alloc, .release = arena_release, .self = NULL},
};

void xfsboot_set_repair(enum xfs_boot_repair mode) {
    boot.mode = mode;
}

uint32_t xfsboot_runs(void) {
    return boot.runs;
}


/* **Each volume its own lock and its own scratch** (L1). The core's scratch
 * is per volume now (`xfs_set_scratch`), so two volumes' operations share
 * nothing and each can have its own lock (`xfs_lock_test`: with one scratch,
 * a lock per volume let one volume's read corrupt another's). The lock is
 * initialised once per holder and never again — a thread that resolved the
 * volume before an unmount may still be waiting on it — and the scratch,
 * about 3.4 MiB, is kept for the slot's next mount, as its cache is. */
int xfsboot_give_own(struct xfs *fs, struct xfsboot_volume *own) {
    if (!own->lock_ready) {
        rwlock_init(&own->lock, irqwait_sleep_port());
        own->lock_ready = true;
    }
    if (own->scratch == NULL) {
        own->scratch = arena_alloc(NULL, xfs_scratch_bytes()); /* zeroed whole pages */
    }
    if (own->scratch == NULL) {
        return KERR_NOMEM;
    }
    xfs_set_lock(fs, &own->lock);
    xfs_set_scratch(fs, own->scratch);
    return KERR_OK;
}

int xfsboot_mount(struct xfs *fs, struct xfsboot_volume *own, struct bcache *cache,
                  const char *what, const struct xfs_clock *clock) {
    int rc = xfsboot_give_own(fs, own);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_enter_exclusive(fs);
    boot.clock = clock;
    boot.now_s = wallclock_seconds();
    rc = xfs_boot_mount(fs, cache, &boot, what);
    xfs_leave(fs);
    return rc;
}

int xfsboot_mount_plain(struct xfs *fs, struct xfsboot_volume *own, struct bcache *cache) {
    int rc = xfsboot_give_own(fs, own);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_enter_exclusive(fs);
    rc = xfs_mount(fs, cache);
    xfs_leave(fs);
    return rc;
}

int xfsboot_check_live(struct xfs *fs, const char *what, struct xfs_repair_report *r) {
    struct xfs_boot_mount live = {.mode = XFS_BOOT_REPAIR_CHECK, .arena = boot.arena,
                                  .now_s = wallclock_seconds()};
    return xfs_check_live(fs, &live, what, r);
}

int xfsboot_repair_live(struct xfs *fs, const char *what, struct xfs_repair_report *r) {
    struct xfs_boot_mount live = {.mode = XFS_BOOT_REPAIR_FORCE, .arena = boot.arena,
                                  .now_s = wallclock_seconds()};
    return xfs_repair_live(fs, &live, what, r);
}
