/* Repair, R4: every sound directory's entries, and its link count.
 *
 * Each directory in the inode table is listed once (no tree walk: a
 * directory cut off from the root is listed too, and nothing recurses). An
 * entry is **kept** when it names a sound inode — which is counted as named
 * (`refs`, `RP_SEEN`) — and **removed** when it names a bad or cleared
 * inode, a free one, or a number no chunk holds: the same three cases
 * `xfs_repair` junks. A directory's link count must then be two plus its
 * subdirectories, the rule XFS keeps.
 *
 * Removal is done after the listing, from a short list of names, because a
 * directory cannot be edited while it is being walked; a directory with more
 * dead entries than the list holds is walked again. A directory that cannot
 * be listed at all is left alone and recorded: the links pass then refuses,
 * because its children would look unnamed when they are not. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#define RP_NAMES XFS_RP_NAMES /* dead names removed per walk of one directory */

/* The walk (`struct xfs_rp_walk`, xfs_internal.h): 4 KiB of names, outside
 * any stack frame — the volume's scratch. */
static struct xfs_rp_walk *walk_of(const struct xfs_rp *rp) {
    return &xfs_scratch_of(rp->fs)->repair_walk;
}

static bool is_dot_or_dotdot(const struct xfs_dirent *e) {
    return (e->name_len == 1u && e->name[0] == '.') ||
           (e->name_len == 2u && e->name[0] == '.' && e->name[1] == '.');
}

/* A sound target: counted as named once more, and as a subdirectory. */
static void count_target(struct xfs_rp_walk *w, uint64_t slot) {
    struct xfs_rp *rp = w->rp;
    rp->state[slot] |= RP_SEEN;
    rp->refs[slot] = rp->refs[slot] == RP_REFS_MAX ? RP_REFS_MAX : (uint16_t)(rp->refs[slot] + 1u);
    w->subdirs += xfs_rp_kind(rp, slot) == RP_DIR ? 1u : 0u;
}

/* A dead entry: kept by name for removal while the list has room. */
static void note_dead(struct xfs_rp_walk *w, const struct xfs_dirent *e) {
    w->dead++;
    if (w->nnames < RP_NAMES) {
        xfs_copy_bytes((uint8_t *)w->name[w->nnames], (const uint8_t *)e->name, e->name_len);
        w->ino[w->nnames] = e->ino;
        w->namelen[w->nnames++] = (uint8_t)e->name_len;
    }
}

static int judge_entry(void *self, const struct xfs_dirent *e) {
    struct xfs_rp_walk *w = self;
    uint64_t slot;
    uint8_t kind;
    if (is_dot_or_dotdot(e)) {
        return KERR_OK;
    }
    kind = xfs_rp_slot_of(w->rp, e->ino, &slot) ? xfs_rp_kind(w->rp, slot) : RP_HOLE;
    if (kind == RP_FILE || kind == RP_DIR) {
        if (w->counting) {
            count_target(w, slot);
        }
        return KERR_OK;
    }
    if (w->counting) {
        kprintf("xfs: repair: entry '%.*s' names inode %llu, which is %s\n", (int)e->name_len,
                e->name, (unsigned long long)e->ino,
                kind == RP_BAD || kind == RP_CLEARED ? "bad" : "not in use");
    }
    note_dead(w, e);
    return KERR_OK;
}

/* A removal by name that took a sound entry instead (a damaged directory
 * can hold one name twice): that inode is named once less, so the links
 * pass sees it unnamed if this was its only name; the dead twin is found by
 * the next walk. */
static void took_a_sound_one(struct xfs_rp *rp, uint64_t ino) {
    uint64_t slot;
    uint8_t kind = xfs_rp_slot_of(rp, ino, &slot) ? xfs_rp_kind(rp, slot) : RP_HOLE;
    if (kind != RP_FILE && kind != RP_DIR) {
        return;
    }
    kprintf("xfs: repair: a removal took inode %llu's entry of the same name\n",
            (unsigned long long)ino);
    rp->refs[slot] = rp->refs[slot] > 0u ? (uint16_t)(rp->refs[slot] - 1u) : 0u;
    rp->state[slot] &= (uint8_t)(rp->refs[slot] == 0u ? ~RP_SEEN : 0xffu);
}

/* Removes the names the walk kept, re-reading the directory before each,
 * whose shape a removal can change. */
__attribute__((noinline)) static int remove_names(struct xfs_rp *rp, uint64_t dirino) {
    const struct xfs_rp_walk *w = walk_of(rp);
    struct xfs_held h = {.n = 0};
    struct xfs_inode dir;
    uint64_t gone = 0;
    int rc = xfs_rp_hold(rp, dirino, &h); /* every name of this walk in one hold */
    for (uint32_t i = 0; rc == KERR_OK && i < w->nnames; i++) {
        rc = xfs_inode_read(rp->fs, dirino, &dir);
        rc = rc != KERR_OK ? rc
                           : xfs_dir_remove(rp->fs, &dir, w->name[i], w->namelen[i],
                                            rp->o->now_s, &gone);
        if (rc == KERR_OK && gone != w->ino[i]) {
            took_a_sound_one(rp, gone);
        }
    }
    xfs_held_leave(&h);
    return rc;
}

/* One walk of directory `dirino`; KERR_OK with the walk filled. */
__attribute__((noinline)) static int walk_dir(struct xfs_rp *rp, uint64_t dirino, bool counting) {
    struct xfs_rp_walk *w = walk_of(rp);
    struct xfs_inode dir;
    int rc = xfs_inode_read(rp->fs, dirino, &dir);
    w->rp = rp;
    w->counting = counting;
    w->subdirs = 0;
    w->dead = 0;
    w->nnames = 0;
    return rc != KERR_OK ? rc : xfs_dir_list(rp->fs, &dir, judge_entry, w);
}

/* Walks until no dead entry is left, removing up to `RP_NAMES` between
 * walks: every pass removes at least one entry, so it ends. Check-only
 * counts the first walk's dead entries and stops. */
static int clean_dir(struct xfs_rp *rp, uint64_t dirino, uint32_t *subdirs) {
    const struct xfs_rp_walk *w = walk_of(rp);
    int rc = walk_dir(rp, dirino, true);
    *subdirs = w->subdirs;
    rp->r->entries_removed += rc == KERR_OK ? w->dead : 0u;
    if (rc != KERR_OK || w->dead == 0 || rp->o->check_only) {
        return rc;
    }
    rc = xfs_rp_will_write(rp);
    while (rc == KERR_OK && w->dead > 0) {
        rc = remove_names(rp, dirino);
        rc = rc != KERR_OK ? rc : walk_dir(rp, dirino, false);
    }
    return rc;
}

/* An inode's link count changed by `delta` under its lock (a live repair). */
static int held_nlink(struct xfs_rp *rp, uint64_t ino, int32_t delta) {
    struct xfs_held h = {.n = 0};
    int rc = xfs_rp_hold(rp, ino, &h);
    rc = rc != KERR_OK ? rc : xfs_inode_adjust_nlink(rp->fs, ino, delta);
    xfs_held_leave(&h);
    return rc;
}

int xfs_rp_set_nlink(struct xfs_rp *rp, uint64_t ino, uint32_t have, uint32_t want) {
    int rc;
    if (have == want) {
        return KERR_OK;
    }
    kprintf("xfs: repair: inode %llu has %u links, %s %u\n", (unsigned long long)ino, have,
            rp->o->check_only ? "should have" : "now", want);
    rp->r->nlinks_fixed++;
    if (rp->o->check_only) {
        return KERR_OK;
    }
    rc = xfs_rp_will_write(rp);
    return rc != KERR_OK ? rc : held_nlink(rp, ino, (int32_t)(want - have));
}

/* A directory's link count against two plus its subdirectories. */
__attribute__((noinline)) static int fix_dir_links(struct xfs_rp *rp, uint64_t dirino,
                                                   uint32_t subdirs) {
    struct xfs_inode dir;
    int rc = xfs_inode_read(rp->fs, dirino, &dir);
    return rc != KERR_OK ? rc : xfs_rp_set_nlink(rp, dirino, dir.nlink, 2u + subdirs);
}

/* One directory: its entries, then its count. One that cannot be listed is
 * recorded and left exactly as it was. */
static int judge_dir(struct xfs_rp *rp, uint64_t dirino) {
    uint32_t subdirs = 0;
    int rc = clean_dir(rp, dirino, &subdirs);
    if (rc == KERR_IO || rc == KERR_UCLEAN || rc == KERR_NOTSUP) {
        kprintf("xfs: repair: directory %llu cannot be listed (%d): left alone\n",
                (unsigned long long)dirino, rc);
        rp->dirs_unread = true;
        return KERR_OK;
    }
    return rc != KERR_OK ? rc : fix_dir_links(rp, dirino, subdirs);
}

int xfs_rp_dirs(struct xfs_rp *rp) {
    int rc = KERR_OK;
    for (uint64_t s = 0; rc == KERR_OK && s < xfs_rp_slots(rp); s++) {
        rc = xfs_rp_kind(rp, s) == RP_DIR ? judge_dir(rp, xfs_rp_ino(rp, s)) : KERR_OK;
    }
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "a directory could not be repaired")
               : rc;
}
