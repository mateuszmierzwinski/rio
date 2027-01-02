/* Repair: the entry point and the order of the passes (ROADMAP §3 R1–R6).
 *
 * **Targeted where the trees hold, rebuilt where they do not.** A group whose
 * headers and trees are sound is taken as it is — its trees walked by
 * `xfs_btree_each`, which refuses one that does not hold together — and the
 * repair fixes what sits on top of them: inodes that are not inodes, entries
 * that name them, inodes nothing names, link counts. A group whose AGF, AGI,
 * free list or a tree fails is **rebuilt first** (R5): its evidence gathered
 * (xfs_repair_evidence.c), its owners recomputed from every sound inode
 * (xfs_repair_owners.c), its trees and headers written again
 * (xfs_repair_rebuild.c) with the bad inodes' blocks still credited to them,
 * so the passes after it find a whole filesystem and recover the dead files
 * from the rebuilt map exactly as from an intact one. Anything that cannot
 * be rebuilt — a secondary superblock, the geometry, owners that clash — is
 * refused with the reason, before anything is written.
 *
 * **What makes it safe to stop half way:** `NEEDSREPAIR` is set on disk
 * before the first change, after a checkpoint (so no older log record can
 * replay over a change this makes), and cleared only after the last change
 * is on the device. A repair cut short leaves a filesystem that refuses a
 * normal mount and asks for the repair again. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

void *xfs_rp_carve(struct xfs_rp *rp, uint64_t bytes) {
    uint64_t need = (bytes + 7u) & ~(uint64_t)7u;
    uint8_t *at = rp->arena_at;
    if (need > rp->arena_left) {
        return NULL;
    }
    for (uint64_t i = 0; i < need; i++) {
        at[i] = 0;
    }
    rp->arena_at += need;
    rp->arena_left -= need;
    return at;
}

/* Swaps two elements of `size` bytes. */
static void swap_bytes(uint8_t *a, uint8_t *b, uint32_t size) {
    for (uint32_t i = 0; i < size; i++) {
        uint8_t t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}

/* Heap sort's sift-down of element `at` within the first `n`. */
static void sift(uint8_t *e, uint32_t at, uint32_t n, uint32_t size,
                 bool (*before)(const void *a, const void *b)) {
    for (;;) {
        uint32_t big = at, l = 2u * at + 1u, r = l + 1u;
        big = l < n && before(e + (uint64_t)big * size, e + (uint64_t)l * size) ? l : big;
        big = r < n && before(e + (uint64_t)big * size, e + (uint64_t)r * size) ? r : big;
        if (big == at) {
            return;
        }
        swap_bytes(e + (uint64_t)at * size, e + (uint64_t)big * size, size);
        at = big;
    }
}

void xfs_rp_sort(void *base, uint32_t n, uint32_t size,
                 bool (*before)(const void *a, const void *b)) {
    uint8_t *e = base;
    for (uint32_t i = n / 2u; i-- > 0;) {
        sift(e, i, n, size, before);
    }
    for (uint32_t i = n; i-- > 1u;) {
        swap_bytes(e, e + (uint64_t)i * size, size);
        sift(e, 0, i, size, before);
    }
}

int xfs_rp_refuse(struct xfs_rp *rp, int rc, const char *why) {
    if (rp->r->refused == NULL) {
        rp->r->refused = why;
        kprintf("xfs: repair stops: %s\n", why);
    }
    return rc;
}

uint64_t xfs_repair_fixes(const struct xfs_repair_report *r) {
    return (uint64_t)r->groups_rebuilt + r->inodes_bad + r->free_inodes_reset + r->entries_removed +
           r->orphans_linked + r->nlinks_fixed + r->dotdot_fixed;
}

/* What must hold before anything is read: a mounted v5 filesystem, an
 * arena, and — to change anything — a writable one. */
static int preconditions(struct xfs *fs, const struct xfs_repair_opts *o) {
    if (fs == NULL || o == NULL || !fs->mounted) {
        return KERR_INVAL;
    }
    if (!fs->v5) {
        kprintf("xfs: repair is for v5 filesystems; this one is v4\n");
        return KERR_NOTSUP;
    }
    if (o->arena == NULL) {
        return KERR_NOMEM;
    }
    return o->check_only || xfs_writable(fs) ? KERR_OK : KERR_ROFS;
}

/* The repair's state over the caller's arena, aligned to eight bytes. */
static void begin(struct xfs_rp *rp, struct xfs *fs, const struct xfs_repair_opts *o,
                  struct xfs_repair_report *r) {
    uintptr_t at = (uintptr_t)o->arena;
    uint64_t skip = ((at + 7u) & ~(uintptr_t)7u) - at;
    *r = (struct xfs_repair_report){0};
    *rp = (struct xfs_rp){.fs = fs, .o = o, .r = r};
    rp->arena_at = (uint8_t *)o->arena + skip;
    rp->arena_left = o->arena_bytes > skip ? o->arena_bytes - skip : 0;
}

int xfs_rp_will_write(struct xfs_rp *rp) {
    int rc;
    if (rp->o->check_only) {
        return KERR_INVAL; /* a pass asked to write in check-only mode: a bug */
    }
    if (rp->writing) {
        return KERR_OK;
    }
    rp->writing = true;
    rc = xfs_flush(rp->fs);
    return rc != KERR_OK ? rc : xfs_needsrepair_set(rp->fs, true);
}

/* The passes, in order; each sees what the last one left. */
/* Who is told how far a check or repair is (a tool's progress bar): one
 * watcher, for the one that runs. */
static void (*watcher)(void *self, uint32_t permille, const char *what);
static void *watcher_self;

void xfs_repair_watch(void (*fn)(void *self, uint32_t permille, const char *what), void *self) {
    watcher = fn;
    watcher_self = self;
}

void xfs_rp_tell(uint32_t permille, const char *what) {
    if (watcher != NULL) {
        watcher(watcher_self, permille > 1000u ? 1000u : permille, what);
    }
}

/* One pass, announced before it starts; skipped once an earlier one failed. */
static int pass(struct xfs_rp *rp, int rc, int (*run)(struct xfs_rp *), uint32_t permille, const char *what) {
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_rp_tell(permille, what);
    return run(rp);
}

static int passes(struct xfs_rp *rp) {
    int rc = pass(rp, KERR_OK, xfs_rp_headers, 0, "Checking the groups' headers");
    rc = pass(rp, rc, xfs_rp_evidence, 60, "Reading the reverse map");
    rc = pass(rp, rc, xfs_rp_scan, 100, "Checking inodes");
    rc = pass(rp, rc, xfs_rp_rebuild, 600, "Checking the groups' trees");
    rc = pass(rp, rc, xfs_rp_clear, 650, "Clearing what is bad");
    rc = pass(rp, rc, xfs_rp_dirs, 700, "Checking folders");
    rc = pass(rp, rc, xfs_rp_links, 900, "Checking link counts");
    rc = pass(rp, rc, xfs_rp_recover, 950, "Recovering what was found");
    xfs_rp_tell(1000u, "Done");
    return rc;
}

/* After the passes: check-only answers; a repair that changed anything,
 * or ran on a filesystem flagged before it, clears the flag last. */
static int finish(struct xfs_rp *rp, int rc) {
    struct xfs *fs = rp->fs;
    if (rc != KERR_OK) {
        return rc; /* NEEDSREPAIR stays: the next repair starts again */
    }
    if (rp->o->check_only) {
        return xfs_repair_fixes(rp->r) != 0 ? KERR_UCLEAN : KERR_OK;
    }
    if (!rp->writing && !fs->needs_repair) {
        return KERR_OK; /* nothing found, nothing written */
    }
    rc = xfs_flush(fs);
    rc = rc != KERR_OK ? rc : xfs_needsrepair_set(fs, false);
    return rc != KERR_OK ? rc : xfs_flush(fs);
}

/* One line with every count, so a boot log says what was done. */
static void report(const struct xfs_rp *rp, int rc) {
    const struct xfs_repair_report *r = rp->r;
    if (r->groups_damaged != 0) {
        kprintf("xfs: repair%s: %u groups damaged, %u rebuilt; %u chunks found by scanning, "
                "%u reverse-map records of bad inodes kept, %u dead inodes unfound\n",
                rp->o->check_only ? " (check only)" : "", r->groups_damaged, r->groups_rebuilt,
                r->chunks_found, r->records_salvaged, r->inodes_unfound);
    }
    kprintf("xfs: repair%s: %u chunks, %llu inodes checked; %u bad, %u free reset, "
            "%u files recovered (%llu blocks kept), %u extents (%llu blocks) freed, "
            "%u dirs salvaged (%u entries), %u entries removed, "
            "%u orphans linked, %u link counts, %u '..' fixed: rc %d\n",
            rp->o->check_only ? " (check only)" : "", r->chunks,
            (unsigned long long)r->inodes_checked, r->inodes_bad, r->free_inodes_reset,
            r->files_recovered, (unsigned long long)r->blocks_recovered, r->extents_freed,
            (unsigned long long)r->blocks_freed, r->dirs_salvaged,
            r->entries_salvaged, r->entries_removed, r->orphans_linked, r->nlinks_fixed,
            r->dotdot_fixed, rc);
}

int xfs_repair(struct xfs *fs, const struct xfs_repair_opts *o, struct xfs_repair_report *r) {
    struct xfs_rp rp;
    int rc = preconditions(fs, o);
    if (rc != KERR_OK) {
        if (r != NULL) {
            *r = (struct xfs_repair_report){.refused = "not mounted, v4, no arena or read-only"};
        }
        return rc;
    }
    begin(&rp, fs, o, r);
    /* The operations that waited for the log go into it first (xfs_txn.c): the passes read blocks as they
     * lie in the cache and sum them themselves, and a block still held owes its checksums until then. */
    rc = xfs_txn_flush(fs);
    if (rc != KERR_OK) {
        return rc;
    }
    fs->repairing = true;
    rc = passes(&rp);
    fs->repairing = false;
    rc = finish(&rp, rc);
    report(&rp, rc);
    return rc;
}

int xfs_rp_hold(struct xfs_rp *rp, uint64_t ino, struct xfs_held *h) {
    return rp->o->live ? xfs_inode_enter(rp->fs, h, ino, true) : KERR_OK;
}
