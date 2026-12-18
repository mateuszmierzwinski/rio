/* Repair, the last pass: a bad regular file's data given to a new file.
 *
 * **The board's case.** `binnacle.db`'s inode is no longer an inode, but its
 * data blocks are where they were and the reverse map still lists every one
 * of them — owner, file offset, length. That is the whole of a file but its
 * size, its mode and its name. So a new regular file is made,
 * `/lost+found/<ino>.recovered`, mode 0600, and given those blocks at those
 * offsets: an extent map built from the records (holes stay holes, an
 * unwritten extent stays unwritten), the records moved from the dead owner
 * to the new one, and a block another file shares (reflink) moved with its
 * share count untouched — the count is of holders, and there are as many as
 * before. The size is the end of the last written block: the true size died
 * with the inode, so the file is rounded up to whole blocks (exact for a
 * SQLite database, whose pages fill blocks).
 *
 * **Last, after the directories and links passes**, which is what keeps the
 * numbers apart: the dead inode stays allocated (and judged bad, so its old
 * name is removed) until its data has a new owner, so neither `/lost+found`
 * nor the new file can be given its number while the reverse map still
 * credits that number with the data. A checkpoint follows each file, so a
 * repair cut short leaves every finished file whole. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#define RECOVERED_SUFFIX ".recovered"
#define NAME_ROOM        40u

/* `<ino>.recovered`, or `<ino>.recovered.<n>` for `n` from 2; its length. */
static uint32_t recovered_name(uint64_t ino, uint32_t n, char out[NAME_ROOM]) {
    char rev[20];
    uint32_t len = 0, k = 0;
    do {
        rev[k++] = (char)('0' + ino % 10u);
        ino /= 10u;
    } while (ino != 0);
    while (k > 0) {
        out[len++] = rev[--k];
    }
    for (const char *s = RECOVERED_SUFFIX; *s != '\0'; s++) {
        out[len++] = *s;
    }
    if (n >= 2u) {
        out[len++] = '.';
        out[len++] = (char)('0' + n % 10u);
    }
    return len;
}

/* The new file, made in `/lost+found` under the first free name. */
__attribute__((noinline)) static int make_file(struct xfs_rp *rp, uint64_t ino, uint64_t *newino) {
    struct xfs_held h = {.n = 0};
    struct xfs_inode lf;
    char name[NAME_ROOM];
    int rc = xfs_rp_hold(rp, rp->lostfound, &h);
    rc = rc != KERR_OK ? rc : KERR_EXIST;
    for (uint32_t n = 1; rc == KERR_EXIST && n <= 9u; n++) {
        uint32_t len = recovered_name(ino, n, name);
        rc = xfs_inode_read(rp->fs, rp->lostfound, &lf);
        rc = rc != KERR_OK ? rc
                           : xfs_create(rp->fs, &lf, name, len, 0100600u, rp->o->now_s, newino);
    }
    xfs_held_leave(&h);
    return rc;
}

/* What the new file's inode is given besides its map. */
struct given {
    uint64_t blocks;
    uint64_t end; /* past the last written block */
    bool shared;
};

/* Appends `e` to the map, joined to the last extent when it continues it. */
static int append(struct xfs_fork_map *m, const struct xfs_extent *e) {
    struct xfs_extent *last = m->count > 0 ? &m->e[m->count - 1u] : NULL;
    if (last != NULL && last->startoff + last->blockcount == e->startoff &&
        last->startblock + last->blockcount == e->startblock && last->unwritten == e->unwritten &&
        (uint64_t)last->blockcount + e->blockcount <= XFS_MAX_EXTLEN) {
        last->blockcount += e->blockcount;
        return KERR_OK;
    }
    if (m->count >= m->cap) {
        return KERR_NOSPC;
    }
    m->e[m->count++] = *e;
    return KERR_OK;
}

/* One kept record into the map, cut into extents a 21-bit count can hold. */
static int map_record(struct xfs *fs, struct xfs_fork_map *m, const struct xfs_rp_extent *r,
                      struct given *g) {
    uint64_t logical = r->offset & XFS_RMAP_OFF_MASK, fsb = xfs_rp_fsb(fs, r);
    bool unwritten = (r->offset & XFS_RMAP_OFF_UNWRITTEN) != 0;
    int rc = KERR_OK;
    for (uint32_t done = 0; rc == KERR_OK && done < r->count;) {
        uint32_t n = r->count - done > XFS_MAX_EXTLEN ? XFS_MAX_EXTLEN : r->count - done;
        struct xfs_extent e = {.startoff = logical + done, .startblock = fsb + done,
                               .blockcount = n, .unwritten = unwritten};
        rc = append(m, &e);
        done += n;
    }
    g->blocks += r->count;
    g->end = unwritten ? g->end : logical + r->count;
    g->shared = g->shared || r->shared;
    return rc;
}

/* The new inode's size, block count and reflink flag. */
static void set_core(struct xfs *fs, uint8_t *di, const struct given *g) {
    xfs_put_be64(di + XFS_DI_SIZE, g->end * fs->blocksize);
    xfs_put_be64(di + XFS_DI_NBLOCKS, xfs_be64(di + XFS_DI_NBLOCKS) + g->blocks);
    if (g->shared) {
        xfs_put_be64(di + XFS_DI_FLAGS2, xfs_be64(di + XFS_DI_FLAGS2) | XFS_DIFLAG2_REFLINK);
    }
}

/* Gives the new (empty) inode the kept records `[first, end)` as its map.
 * Runs to 27 lines: the inode's buffer is held from the load to the store,
 * and splitting would pass it across (Rule 11, Locking / lifetime). */
__attribute__((noinline)) static int give_map(struct xfs_rp *rp, uint64_t newino, uint32_t first,
                                              uint32_t end, struct given *g) {
    struct xfs *fs = rp->fs;
    struct xfs_fork_map m;
    struct bbuf *b;
    uint64_t block;
    uint32_t boffset;
    uint8_t *di;
    xfs_inode_place(fs, newino, &block, &boffset);
    int rc = bcache_get(fs->cache, block, &b);
    if (rc != KERR_OK) {
        return rc;
    }
    di = b->data + boffset;
    rc = xfs_fork_load(fs, di, &m);
    rc = rc == KERR_OK && m.count != 0 ? KERR_EXIST : rc; /* only into an empty file */
    for (uint32_t i = first; rc == KERR_OK && i < end; i++) {
        rc = rp->ext[i].keep ? map_record(fs, &m, &rp->ext[i], g) : KERR_OK;
    }
    if (rc == KERR_OK) {
        set_core(fs, di, g);
        rc = xfs_fork_store(fs, newino, di, &m);
        xfs_reseal(fs, di, fs->inodesize, XFS_DI_CRC);
        bcache_dirty(b);
    }
    bcache_put(fs->cache, b);
    return rc;
}

/* Every kept record's reverse-map entry moved from the dead owner to the
 * new one; a shared block is mapped as a share. */
static int move_owners(struct xfs_rp *rp, uint64_t newino, uint32_t first, uint32_t end) {
    struct xfs *fs = rp->fs;
    int rc = KERR_OK;
    for (uint32_t i = first; rc == KERR_OK && i < end; i++) {
        const struct xfs_rp_extent *e = &rp->ext[i];
        uint64_t fsb = xfs_rp_fsb(fs, e);
        if (!e->keep) {
            continue;
        }
        rc = xfs_rmap_unmap(fs, fsb, e->count, e->owner, e->offset);
        if (rc == KERR_OK) {
            rc = e->shared ? xfs_rmap_map_shared(fs, fsb, e->count, newino, e->offset)
                           : xfs_rmap_map(fs, fsb, e->count, newino, e->offset);
        }
    }
    return rc;
}

/* One bad file recovered: made, mapped, its blocks re-owned, the dead
 * inode freed, all on the device before the next. */
static int recover_one(struct xfs_rp *rp, uint64_t ino) {
    struct given g = {0};
    uint64_t newino = 0;
    uint32_t first, end;
    int rc = xfs_rp_will_write(rp);
    xfs_rp_records_of(rp, ino, &first, &end);
    rc = rc != KERR_OK || rp->lostfound != 0 ? rc : xfs_rp_lost_found(rp);
    rc = rc != KERR_OK ? rc : make_file(rp, ino, &newino);
    rc = rc != KERR_OK ? rc : give_map(rp, newino, first, end, &g);
    rc = rc != KERR_OK ? rc : move_owners(rp, newino, first, end);
    rc = rc != KERR_OK ? rc : xfs_rp_free_inode(rp, ino);
    rc = rc != KERR_OK ? rc : xfs_flush(rp->fs);
    if (rc == KERR_OK) {
        kprintf("xfs: repair: inode %llu recovered as inode %llu in /lost+found: %llu blocks, "
                "%llu bytes\n", (unsigned long long)ino, (unsigned long long)newino,
                (unsigned long long)g.blocks, (unsigned long long)(g.end * rp->fs->blocksize));
    }
    return rc;
}

int xfs_rp_recover(struct xfs_rp *rp) {
    int rc = KERR_OK;
    if (rp->o->check_only) {
        return KERR_OK; /* said by the plan, line by line */
    }
    for (uint32_t i = 0; rc == KERR_OK && i < rp->nbad; i++) {
        rc = rp->fate[i] == RP_FATE_FILE ? recover_one(rp, rp->bad[i]) : KERR_OK;
    }
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "recovering a bad file's data failed")
               : rc;
}
