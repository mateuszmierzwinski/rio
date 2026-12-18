/* Repair at mount (ROADMAP §3 R6): what a boot does with a volume.
 *
 * The kernel sets `NEEDSREPAIR` on disk when it meets a corrupt inode at
 * run time (R1), and a flagged filesystem refuses a normal mount. A board
 * with no console and no Linux cannot be repaired by hand, so the mount
 * does it: the volume is mounted for repair, `xfs_repair` runs over an
 * arena the caller's port provides, and the volume is mounted again
 * normally. The policy (`enum xfs_boot_repair`) is the operator's, from
 * `minikern.xfs_repair`.
 *
 * Here rather than in the kernel so that the whole sequence — refusals,
 * the arena retried at the size the repair asked for, the read-only
 * fallbacks — is host-tested on real `mkfs.xfs` images (`xfs_writecheck`
 * step `bootrepair`), which the board itself cannot be. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_internal.h"

#define ARENA_FIRST    (16u << 20) /* the board's root needs a few MiB; extents take the rest */
#define ARENA_SLACK    (4u << 20)  /* added to what a too-small arena asked for */
#define ARENA_MAX      (1u << 30)  /* past this the request is not believed */
#define ARENA_ATTEMPTS 3u          /* the first size, then what it asked, then what that asked */

static const char *mode_name(enum xfs_boot_repair mode) {
    static const char *const names[] = {"(absent)", "1", "check", "off"};
    return (uint32_t)mode < 4u ? names[mode] : "?";
}

/* One repair over an arena of `bytes` from the port. */
static int run_with_arena(struct xfs *fs, const struct xfs_boot_mount *b, bool check_only,
                          uint64_t bytes, struct xfs_repair_report *r) {
    void *arena = b->arena.alloc(b->arena.self, bytes);
    struct xfs_repair_opts o = {.check_only = check_only, .arena = arena, .arena_bytes = bytes,
                                .now_s = b->now_s, .live = b->live};
    int rc;
    if (arena == NULL) {
        *r = (struct xfs_repair_report){.refused = "no memory for the repair's arena"};
        return KERR_NOMEM;
    }
    rc = xfs_repair(fs, &o, r);
    b->arena.release(b->arena.self, arena);
    return rc;
}

/* A repair, retried with the arena a too-small one asked for. Nothing is
 * written before the arena is known to be large enough (the table and the
 * records are carved before the first write), so a retry starts from the
 * same disk. */
static int run_repair(struct xfs *fs, struct xfs_boot_mount *b, bool check_only, const char *what,
                      struct xfs_repair_report *r) {
    uint64_t bytes = b->arena_first != 0 ? b->arena_first : ARENA_FIRST;
    int rc = KERR_NOMEM;
    b->runs++;
    kprintf("xfs: boot repair: %s: %s (minikern.xfs_repair=%s)\n", what,
            check_only ? "checking, writing nothing" : "repairing", mode_name(b->mode));
    for (uint32_t i = 0; i < ARENA_ATTEMPTS && rc == KERR_NOMEM; i++) {
        rc = run_with_arena(fs, b, check_only, bytes, r);
        if (rc != KERR_NOMEM || r->arena_needed <= bytes || r->arena_needed > ARENA_MAX) {
            break;
        }
        kprintf("xfs: boot repair: %s: an arena of %llu KiB was too small; again with %llu\n",
                what, (unsigned long long)(bytes >> 10),
                (unsigned long long)((r->arena_needed + ARENA_SLACK) >> 10));
        bytes = r->arena_needed + ARENA_SLACK;
    }
    b->last = *r;
    b->last_rc = rc;
    return rc;
}

/* The mount itself, the clock port installed right after it — before
 * anything can charge a quota. `repair_mount` holds for this mount only. */
static int mount_with(struct xfs *fs, struct bcache *cache, const struct xfs_boot_mount *b,
                      bool for_repair) {
    int rc;
    fs->repair_mount = for_repair;
    rc = xfs_mount(fs, cache);
    if (b->clock != NULL) {
        xfs_set_clock(fs, b->clock);
    }
    fs->repair_mount = false;
    return rc;
}

static void read_only(struct xfs *fs, const char *what, const char *why) {
    fs->write_refused = true;
    kprintf("xfs: boot repair: %s: mounted READ-ONLY: %s\n", what, why);
}

/* After a finished repair: dropped and mounted again, normally — which
 * must now work, or the volume is mounted read-only for repair. */
static int remount_normally(struct xfs *fs, struct bcache *cache, const struct xfs_boot_mount *b,
                            const char *what) {
    int rc = xfs_flush(fs);
    bcache_invalidate(cache);
    rc = rc != KERR_OK ? rc : mount_with(fs, cache, b, false);
    if (rc == KERR_OK) {
        kprintf("xfs: boot repair: %s: repaired, mounted normally\n", what);
        return KERR_OK;
    }
    kprintf("xfs: boot repair: %s: the mount after the repair answered %d\n", what, rc);
    bcache_invalidate(cache);
    rc = mount_with(fs, cache, b, true);
    if (rc == KERR_OK) {
        read_only(fs, what, "a normal mount refused it after the repair");
    }
    return rc;
}

/* `check`: the report, and nothing written. */
static void check_only(struct xfs *fs, struct xfs_boot_mount *b, const char *what) {
    struct xfs_repair_report r;
    int rc = run_repair(fs, b, true, what, &r);
    if (rc == KERR_OK) {
        kprintf("xfs: boot repair: %s: the check found nothing to repair\n", what);
    } else if (rc == KERR_UCLEAN) {
        kprintf("xfs: boot repair: %s: the check found %llu thing(s) to repair; "
                "minikern.xfs_repair=1 repairs them\n", what,
                (unsigned long long)xfs_repair_fixes(&r));
    } else {
        kprintf("xfs: boot repair: %s: the check could not finish (rc %d): %s\n", what, rc,
                r.refused != NULL ? r.refused : "-");
    }
    if (fs->needs_repair) {
        read_only(fs, what, "it is flagged NEEDSREPAIR and minikern.xfs_repair=check writes nothing");
    }
}

/* A repair, then a normal mount; read-only when it cannot or will not. */
static int repair(struct xfs *fs, struct bcache *cache, struct xfs_boot_mount *b,
                  const char *what) {
    struct xfs_repair_report r;
    int rc;
    if (!xfs_writable(fs)) {
        read_only(fs, what, "it cannot be written (a log that would not replay, or a "
                            "read-only device), so it cannot be repaired");
        return KERR_OK;
    }
    rc = run_repair(fs, b, false, what, &r);
    if (rc == KERR_OK) {
        return remount_normally(fs, cache, b, what);
    }
    kprintf("xfs: boot repair: %s: the repair refused or failed (rc %d): %s\n", what, rc,
            r.refused != NULL ? r.refused : "-");
    read_only(fs, what, "the repair did not finish; NEEDSREPAIR stays for the next boot");
    return KERR_OK;
}

/* The policy, once the volume is mounted for repair. */
static int decide(struct xfs *fs, struct bcache *cache, struct xfs_boot_mount *b,
                  const char *what) {
    switch (b->mode) {
    case XFS_BOOT_REPAIR_OFF:
        if (fs->needs_repair) {
            read_only(fs, what, "it is flagged NEEDSREPAIR and minikern.xfs_repair=off");
        }
        return KERR_OK;
    case XFS_BOOT_REPAIR_CHECK:
        check_only(fs, b, what);
        return KERR_OK;
    case XFS_BOOT_REPAIR_FORCE:
        return repair(fs, cache, b, what);
    default:
        return fs->needs_repair ? repair(fs, cache, b, what) : KERR_OK;
    }
}

int xfs_boot_mount(struct xfs *fs, struct bcache *cache, struct xfs_boot_mount *b,
                   const char *what) {
    int rc = mount_with(fs, cache, b, true);
    if (rc != KERR_OK) {
        return rc;
    }
    if (fs->needs_repair) {
        kprintf("xfs: boot repair: %s carries NEEDSREPAIR\n", what);
    }
    if (!fs->v5 && b->mode != XFS_BOOT_REPAIR_AUTO) {
        kprintf("xfs: boot repair: %s is v4: repair is for v5 only, mounted as it is\n", what);
        return KERR_OK; /* v4 has no NEEDSREPAIR to carry */
    }
    return decide(fs, cache, b, what);
}

/* Under the shared hold: one check at a time, then the cache written and its
 * clean copies dropped, so the passes read the device and nothing dirty can
 * appear (every writer is outside). The state the passes keep is module
 * static, which is why a second check is refused rather than let in. */
static int begin_live_check(struct xfs *fs) {
    int rc;
    if (!fs->mounted) {
        return KERR_NODEV;
    }
    if (xfs_scratch_of(fs)->live_checking) {
        return KERR_BUSY;
    }
    xfs_scratch_of(fs)->live_checking = true;
    rc = xfs_writable(fs) ? xfs_flush(fs) : KERR_OK;
    if (rc != KERR_OK) {
        xfs_scratch_of(fs)->live_checking = false;
        return rc;
    }
    bcache_invalidate(fs->cache);
    return KERR_OK;
}

/* The boot's run on a volume in use: under the volume lock **shared**, the
 * cache written and dropped first (`begin_live_check`), one at a time. A
 * repair needs a writable volume, locks each object it changes (`live`), and
 * on success drops an R1 flag a reader left pending before it: that damage is
 * what it has just repaired. */
static int run_live(struct xfs *fs, struct xfs_boot_mount *b, bool check_only, const char *what,
                    struct xfs_repair_report *r) {
    int rc;
    xfs_enter_shared(fs);
    rc = check_only || xfs_writable(fs) ? begin_live_check(fs) : KERR_ROFS;
    if (rc == KERR_OK) {
        b->live = true;
        rc = run_repair(fs, b, check_only, what, r);
        fs->repair_flag_pending = check_only || rc != KERR_OK ? fs->repair_flag_pending : false;
        xfs_scratch_of(fs)->live_checking = false;
    } else {
        *r = (struct xfs_repair_report){.refused = rc == KERR_BUSY ? "a check is already running"
                                                 : rc == KERR_ROFS ? "the volume is read-only"
                                                                   : "the volume could not be "
                                                                     "flushed or is not mounted"};
    }
    xfs_leave(fs);
    return rc;
}

int xfs_check_live(struct xfs *fs, struct xfs_boot_mount *b, const char *what,
                   struct xfs_repair_report *r) {
    return run_live(fs, b, true, what, r);
}

int xfs_repair_live(struct xfs *fs, struct xfs_boot_mount *b, const char *what,
                    struct xfs_repair_report *r) {
    return run_live(fs, b, false, what, r);
}
