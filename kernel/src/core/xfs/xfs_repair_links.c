/* Repair, R4: inodes nothing names, and files' link counts.
 *
 * After the directories pass every sound inode some sound directory names
 * is marked, with how many names it has. One that is marked nowhere — a
 * child of a directory that was cleared, the top of a subtree cut off — is
 * linked into `/lost+found` under its inode number, which is what
 * `xfs_repair` does and what `lost+found` is for; a directory moved there
 * has its `..` pointed at it and gives it a link. Then every file's link
 * count is made the number of names it has.
 *
 * **Refused when a directory could not be listed**: its children would look
 * unnamed while still named there, and linking them again would give them a
 * name too many. The root, the realtime and quota files and inodes with no
 * links (unlinked, held open when the machine stopped) are never orphans. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#define LOST_FOUND     "lost+found"
#define LOST_FOUND_LEN 10u
#define NULL_INO       ((uint64_t)-1)

/* Whether the superblock names this inode for a file of its own. */
static bool is_meta(const struct xfs *fs, uint64_t ino) {
    const uint64_t meta[] = {fs->rootino, fs->rbmino, fs->rsumino,
                             fs->uquotino, fs->gquotino, fs->pquotino};
    for (uint32_t i = 0; i < sizeof meta / sizeof meta[0]; i++) {
        if (meta[i] == ino && ino != 0 && ino != NULL_INO) {
            return true;
        }
    }
    return false;
}

/* `v` in decimal at `out`, unterminated; its length. */
static uint32_t decimal(uint64_t v, char *out) {
    char rev[20];
    uint32_t n = 0;
    do {
        rev[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v != 0);
    for (uint32_t i = 0; i < n; i++) {
        out[i] = rev[n - 1u - i];
    }
    return n;
}

/* The table's record of an inode now named once. */
static void mark_named(struct xfs_rp *rp, uint64_t ino, uint8_t kind) {
    uint64_t slot;
    if (xfs_rp_slot_of(rp, ino, &slot)) {
        rp->state[slot] = (uint8_t)(kind | RP_SEEN | RP_NLINK1);
        rp->refs[slot] = 1u;
    }
}

/* `/lost+found` made in the root `root` (mode 0700), the root locked for it. */
__attribute__((noinline)) static int make_lost_found(struct xfs_rp *rp, struct xfs_inode *root,
                                                     uint64_t *ino) {
    struct xfs *fs = rp->fs;
    struct xfs_held h = {.n = 0};
    int rc = xfs_rp_hold(rp, fs->rootino, &h);
    rc = rc != KERR_OK ? rc : xfs_mkdir(fs, root, LOST_FOUND, LOST_FOUND_LEN, rp->o->now_s, ino);
    xfs_held_leave(&h);
    rc = rc != KERR_OK ? rc : xfs_inode_read(fs, *ino, root);
    return rc != KERR_OK ? rc : xfs_chmod(fs, root, 0700u, rp->o->now_s);
}

/* `/lost+found`, made (mode 0700) when the root has none. */
__attribute__((noinline)) int xfs_rp_lost_found(struct xfs_rp *rp) {
    struct xfs *fs = rp->fs;
    struct xfs_inode ip;
    uint64_t ino = 0;
    int rc = xfs_inode_read(fs, fs->rootino, &ip);
    rc = rc != KERR_OK ? rc
                       : xfs_dir_lookup(fs, &ip, LOST_FOUND, LOST_FOUND_LEN, &ino);
    if (rc == KERR_NOENT) {
        rc = xfs_rp_will_write(rp);
        rc = rc != KERR_OK ? rc : make_lost_found(rp, &ip, &ino);
        mark_named(rp, ino, RP_DIR);
    } else if (rc == KERR_OK) {
        rc = xfs_inode_read(fs, ino, &ip);
        rc = rc != KERR_OK || xfs_is_dir(&ip) ? rc : KERR_NOTDIR;
    }
    rp->lostfound = rc == KERR_OK ? ino : 0;
    return rc == KERR_OK ? rc : xfs_rp_refuse(rp, rc, "no usable /lost+found");
}

/* An inode's mode and size, read alone so its frame holds nothing else. */
__attribute__((noinline)) static int mode_of(struct xfs *fs, uint64_t ino, uint16_t *mode,
                                             uint64_t *size) {
    struct xfs_inode ip = {0};
    int rc = xfs_inode_read(fs, ino, &ip);
    *mode = (uint16_t)ip.mode;
    *size = ip.size;
    return rc;
}

/* An entry for `ino` in `/lost+found`, named by its number. */
__attribute__((noinline)) static int add_to_lost_found(struct xfs_rp *rp, uint64_t ino,
                                                       uint16_t mode) {
    struct xfs_held h = {.n = 0};
    struct xfs_inode lf;
    char name[20];
    uint32_t len = decimal(ino, name);
    int rc = xfs_rp_hold(rp, rp->lostfound, &h);
    rc = rc != KERR_OK ? rc : xfs_inode_read(rp->fs, rp->lostfound, &lf);
    rc = rc != KERR_OK ? rc
                       : xfs_dir_add(rp->fs, &lf, name, len, ino, xfs_ftype_of_mode(mode),
                                     rp->o->now_s);
    xfs_held_leave(&h);
    return rc;
}

/* A shortform directory's parent, in its inode's header. KERR_NOTSUP when
 * the header keeps four-byte numbers and the parent needs eight. */
static int sf_set_parent(struct xfs_rp *rp, uint64_t dirino, uint64_t parent, bool *changed) {
    struct xfs *fs = rp->fs;
    struct bbuf *b;
    uint64_t block;
    uint32_t boffset;
    xfs_inode_place(fs, dirino, &block, &boffset);
    int rc = bcache_get(fs->cache, block, &b);
    uint8_t *sf = rc == KERR_OK ? b->data + boffset + fs->dinode_size : NULL;
    bool wide = sf != NULL && sf[XFS_DIR_SF_I8COUNT] != 0;
    if (rc != KERR_OK || (!wide && parent > 0xffffffffu)) {
        rc = rc != KERR_OK ? rc : KERR_NOTSUP;
    } else if ((wide ? xfs_be64(sf + XFS_DIR_SF_PARENT) : xfs_be32(sf + XFS_DIR_SF_PARENT)) !=
               parent) {
        if (wide) {
            xfs_put_be64(sf + XFS_DIR_SF_PARENT, parent);
        } else {
            xfs_put_be32(sf + XFS_DIR_SF_PARENT, (uint32_t)parent);
        }
        xfs_reseal(fs, b->data + boffset, fs->inodesize, XFS_DI_CRC);
        bcache_dirty(b);
        *changed = true;
    }
    if (sf != NULL) {
        bcache_put(fs->cache, b);
    }
    return rc;
}

/* A block-form directory's `..`: the second entry of its first block, whose
 * number is rewritten in place (the hash index is of the name, which does
 * not change). One-block directory blocks only. */
static int block_set_parent(struct xfs_rp *rp, const struct xfs_inode *dir, uint64_t parent,
                            bool *changed) {
    struct xfs *fs = rp->fs;
    uint64_t fsb;
    uint32_t at = fs->dir_data_hdr + xfs_dir_entry_size(fs, 1u);
    int rc = fs->dirblocks == 1u ? xfs_dir_raw_load(fs, dir, 0, &fsb) : KERR_NOTSUP;
    uint8_t *e = fs->dirblock + at;
    if (rc != KERR_OK || e[8] != 2u || e[9] != '.' || e[10] != '.') {
        return rc != KERR_OK ? rc : KERR_NOTSUP; /* `..` is not where the format puts it */
    }
    if (xfs_be64(e) == parent) {
        return KERR_OK;
    }
    xfs_put_be64(e, parent);
    *changed = true;
    return xfs_dir_raw_store(fs, fsb);
}

/* Points directory `dirino`'s `..` at `parent`, whatever its shape. */
__attribute__((noinline)) static int set_parent(struct xfs_rp *rp, uint64_t dirino,
                                                uint64_t parent) {
    struct xfs_held h = {.n = 0};
    struct xfs_inode dir;
    bool changed = false;
    int rc = xfs_rp_hold(rp, dirino, &h);
    rc = rc != KERR_OK ? rc : xfs_inode_read(rp->fs, dirino, &dir);
    if (rc == KERR_OK) {
        rc = dir.format == XFS_DINODE_FMT_LOCAL ? sf_set_parent(rp, dirino, parent, &changed)
                                                : block_set_parent(rp, &dir, parent, &changed);
    }
    xfs_held_leave(&h);
    rp->r->dotdot_fixed += changed ? 1u : 0u;
    return rc;
}

/* One unnamed inode into `/lost+found`; a directory's `..` and the new
 * parent's link count follow it. */
static int link_orphan(struct xfs_rp *rp, uint64_t ino) {
    uint16_t mode = 0;
    uint64_t size = 0;
    bool dir;
    int rc = mode_of(rp->fs, ino, &mode, &size);
    dir = (mode & 0170000u) == 0040000u;
    kprintf("xfs: repair: inode %llu (%s, %llu bytes) is named nowhere: /lost+found/%llu\n",
            (unsigned long long)ino, dir ? "directory" : "file", (unsigned long long)size,
            (unsigned long long)ino);
    rc = rc != KERR_OK ? rc : add_to_lost_found(rp, ino, mode);
    rc = rc != KERR_OK || !dir ? rc : set_parent(rp, ino, rp->lostfound);
    return rc != KERR_OK || !dir ? rc : xfs_inode_adjust_nlink(rp->fs, rp->lostfound, 1);
}

/* Whether table slot `s` is a sound inode nothing names that should be. */
static bool is_orphan(const struct xfs_rp *rp, uint64_t s) {
    uint8_t kind = xfs_rp_kind(rp, s);
    return (kind == RP_FILE || kind == RP_DIR) &&
           (rp->state[s] & (RP_SEEN | RP_NLINK0)) == 0 && !is_meta(rp->fs, xfs_rp_ino(rp, s));
}

/* Every orphan counted, and outside check-only linked. Counted as named
 * either way, so the link counts below judge it as it will be. */
static int link_orphans(struct xfs_rp *rp) {
    int rc = KERR_OK;
    for (uint64_t s = 0; rc == KERR_OK && s < xfs_rp_slots(rp); s++) {
        if (!is_orphan(rp, s)) {
            continue;
        }
        rp->r->orphans_linked++;
        rp->state[s] |= RP_SEEN;
        rp->refs[s] = 1u;
        if (rp->o->check_only) {
            continue;
        }
        rc = xfs_rp_will_write(rp);
        rc = rc != KERR_OK || rp->lostfound != 0 ? rc : xfs_rp_lost_found(rp);
        rc = rc != KERR_OK ? rc : link_orphan(rp, xfs_rp_ino(rp, s));
    }
    return rc;
}

/* A file's link count, read only when the table cannot already say it is
 * one name and one link. */
__attribute__((noinline)) static int fix_file(struct xfs_rp *rp, uint64_t s) {
    struct xfs_inode ip;
    uint64_t ino = xfs_rp_ino(rp, s);
    int rc;
    if ((rp->state[s] & RP_NLINK1) != 0 && rp->refs[s] == 1u) {
        return KERR_OK;
    }
    rc = xfs_inode_read(rp->fs, ino, &ip);
    return rc != KERR_OK ? rc : xfs_rp_set_nlink(rp, ino, ip.nlink, rp->refs[s]);
}

static int fix_file_links(struct xfs_rp *rp) {
    int rc = KERR_OK;
    for (uint64_t s = 0; rc == KERR_OK && s < xfs_rp_slots(rp); s++) {
        bool unlinked_open = (rp->state[s] & RP_NLINK0) != 0 && rp->refs[s] == 0u;
        if (xfs_rp_kind(rp, s) == RP_FILE && !unlinked_open && rp->refs[s] != RP_REFS_MAX &&
            !is_meta(rp->fs, xfs_rp_ino(rp, s))) {
            rc = fix_file(rp, s);
        }
    }
    return rc;
}

int xfs_rp_links(struct xfs_rp *rp) {
    int rc;
    if (rp->dirs_unread) {
        return xfs_rp_refuse(rp, KERR_NOTSUP,
                             "a directory could not be listed: orphans and link counts left (R5)");
    }
    rc = link_orphans(rp);
    rc = rc != KERR_OK ? rc : fix_file_links(rp);
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "linking an orphan or a link count failed")
               : rc;
}
