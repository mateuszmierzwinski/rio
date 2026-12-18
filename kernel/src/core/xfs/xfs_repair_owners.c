/* Repair, R5: who owns each block of a damaged group.
 *
 * **The group's trees are rebuilt from what owns its blocks**, the way
 * `xfs_repair` rebuilds them — never from the trees themselves, which are
 * what failed. The owners are:
 *
 *   - the group's own structures: its header sectors (`OWN_FS`), the
 *     internal log when it lies here (`OWN_LOG`) and its inode chunks
 *     (`OWN_INODES`, from the evidence pass's records, holes left out);
 *   - **every sound inode of the filesystem**, whatever group it is in —
 *     a file in group 0 can own blocks in group 4 — through its forks: data
 *     extents (not a realtime file's, which are on the other device),
 *     attribute extents and both forks' b-tree blocks;
 *   - the bad inodes' blocks, from the evidence: the reverse map's records
 *     of them, which is what R3 then recovers their data from. Evidence
 *     never outranks a sound inode: a record overlapping what a sound
 *     inode's fork says — or, with reflink, overlapping anything but a
 *     sound file's data, which may legitimately be shared — is dropped.
 *
 * Sound owners that overlap where nothing may (two of anything without
 * reflink, or anything over a structure, a tree block or an attribute
 * block) refuse the rebuild: which one is right is not knowable here.
 * The records are then merged per owner — the checker's rule, the order it
 * merges in — and put in the reverse map's key order. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#include <stddef.h>

void *xfs_rp_build_take(struct xfs_rp *rp, struct xfs_rp_build *b, uint64_t bytes) {
    uint64_t need = (bytes + 7u) & ~(uint64_t)7u;
    void *at = b->scratch + b->used;
    if (need > b->room - b->used) {
        rp->r->arena_needed = rp->o->arena_bytes + need + (8u << 20);
        (void)xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold a group's rebuild");
        return NULL;
    }
    b->used += need;
    return at;
}

/* Appends one record. The owner list grows at the front of the scratch,
 * so it is the one thing taken before the walk ends. */
static int add(struct xfs_rp *rp, struct xfs_rp_build *b, uint32_t start, uint32_t count,
               uint64_t owner, uint64_t offset, uint32_t kind) {
    struct xfs_rp_owner *o = xfs_rp_build_take(rp, b, sizeof *o);
    if (o == NULL) {
        return KERR_NOMEM;
    }
    *o = (struct xfs_rp_owner){{.start = start, .count = count, .owner = owner, .offset = offset},
                               kind};
    b->nown++;
    return KERR_OK;
}

/* ── the group's structures ───────────────────────────────────────────── */

/* The header blocks: the superblock, AGF, AGI and AGFL sectors. */
static uint32_t header_blocks(const struct xfs *fs) {
    return (XFS_AGFL_SECTOR * fs->sectsize) / fs->blocksize + 1u;
}

/* Each inode block of a chunk record, holes left out; a block shared by
 * several chunks (inodes smaller than a block's 64th) once. */
static int add_chunk(struct xfs_rp *rp, struct xfs_rp_build *b, const uint8_t *rec,
                     uint32_t *last) {
    const struct xfs *fs = rp->fs;
    uint32_t startino = xfs_be32(rec + XFS_INOBT_REC_STARTINO);
    uint64_t holes = xfs_inobt_holes(fs, rec);
    uint32_t per = fs->inopblock < XFS_INODES_PER_CHUNK ? fs->inopblock : XFS_INODES_PER_CHUNK;
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < XFS_INODES_PER_CHUNK; i += per) {
        uint64_t mask = (per == 64u ? ~(uint64_t)0 : (((uint64_t)1 << per) - 1u)) << i;
        uint32_t agbno = (startino + i) >> fs->inopblog;
        if ((holes & mask) == mask || agbno == *last) {
            continue;
        }
        *last = agbno;
        rc = add(rp, b, agbno, 1u, XFS_RMAP_OWN_INODES, 0, RP_OWN_META);
    }
    return rc;
}

static int add_structures(struct xfs_rp *rp, struct xfs_rp_build *b) {
    const struct xfs *fs = rp->fs;
    uint32_t last = XFS_NULL_AGBNO;
    int rc = add(rp, b, 0, header_blocks(fs), XFS_RMAP_OWN_FS, 0, RP_OWN_META);
    if (rc == KERR_OK && fs->logstart != 0 && xfs_fsb_ag(fs, fs->logstart) == b->g->agno) {
        uint32_t at = (uint32_t)(fs->logstart & (((uint64_t)1 << fs->agblklog) - 1u));
        rc = add(rp, b, at, fs->logblocks, XFS_RMAP_OWN_LOG, 0, RP_OWN_META);
    }
    for (uint32_t i = 0; rc == KERR_OK && i < b->g->nchunks; i++) {
        rc = add_chunk(rp, b, b->g->chunks + (uint64_t)i * XFS_INOBT_REC_SIZE, &last);
    }
    return rc;
}

/* ── every sound inode's forks ────────────────────────────────────────── */

/* The part of a fork in this group: its extents (unless they are on the
 * realtime device) and its tree blocks. */
static int add_map(struct xfs_rp *rp, struct xfs_rp_build *b, uint64_t ino,
                   const struct xfs_fork_map *m, bool attr, bool realtime) {
    const struct xfs *fs = rp->fs;
    uint64_t mask = ((uint64_t)1 << fs->agblklog) - 1u, flag = attr ? XFS_RMAP_OFF_ATTR : 0;
    const uint64_t *tree;
    uint32_t ntree = xfs_fork_loaded_blocks(rp->fs, &tree);
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && !realtime && i < m->count; i++) {
        const struct xfs_extent *e = &m->e[i];
        if (xfs_fsb_ag(fs, e->startblock) == b->g->agno) {
            rc = add(rp, b, (uint32_t)(e->startblock & mask), e->blockcount, ino,
                     xfs_rmap_offset_of(e, 0) | flag, attr ? RP_OWN_META : RP_OWN_DATA);
        }
    }
    for (uint32_t i = 0; rc == KERR_OK && i < ntree; i++) {
        if (xfs_fsb_ag(fs, tree[i]) == b->g->agno) {
            rc = add(rp, b, (uint32_t)(tree[i] & mask), 1u, ino, XFS_RMAP_OFF_BMBT | flag,
                     RP_OWN_META);
        }
    }
    return rc;
}

/* One fork of a sound inode, when it is a map of blocks at all. */
static int add_fork(struct xfs_rp *rp, struct xfs_rp_build *b, uint64_t ino, const uint8_t *di,
                    enum xfs_fork_which w) {
    bool attr = w == XFS_ATTR_FORK;
    uint8_t fmt = di[attr ? XFS_DI_AFORMAT : XFS_DI_FORMAT];
    bool realtime = !attr && (xfs_be16(di + XFS_DI_FLAGS) & XFS_DIFLAG_REALTIME) != 0;
    struct xfs_fork_map m;
    int rc;
    if ((attr && di[XFS_DI_FORKOFF] == 0) ||
        (fmt != XFS_DINODE_FMT_EXTENTS && fmt != XFS_DINODE_FMT_BTREE)) {
        return KERR_OK;
    }
    rc = xfs_fork_load_which(rp->fs, di, w, &m);
    if (rc != KERR_OK) {
        kprintf("xfs: repair: inode %llu passed its checks but its %s fork cannot be read "
                "(rc %d)\n", (unsigned long long)ino, attr ? "attribute" : "data", rc);
        return xfs_rp_refuse(rp, KERR_NOTSUP, "a sound inode's fork cannot be read, so who "
                             "owns a damaged group's blocks is not known");
    }
    return add_map(rp, b, ino, &m, attr, realtime);
}

static int add_inode(struct xfs_rp *rp, struct xfs_rp_build *b, uint64_t ino) {
    struct bbuf *bb;
    uint64_t block;
    uint32_t boffset;
    int rc;
    xfs_inode_place(rp->fs, ino, &block, &boffset);
    rc = bcache_get(rp->fs->cache, block, &bb);
    if (rc != KERR_OK) {
        return xfs_rp_refuse(rp, rc, "a sound inode could not be read for the rebuild");
    }
    rc = add_fork(rp, b, ino, bb->data + boffset, XFS_DATA_FORK);
    rc = rc != KERR_OK ? rc : add_fork(rp, b, ino, bb->data + boffset, XFS_ATTR_FORK);
    bcache_put(rp->fs->cache, bb);
    return rc;
}

static int add_inodes(struct xfs_rp *rp, struct xfs_rp_build *b) {
    int rc = KERR_OK;
    for (uint64_t s = 0; rc == KERR_OK && s < xfs_rp_slots(rp); s++) {
        uint8_t kind = xfs_rp_kind(rp, s);
        rc = kind == RP_FILE || kind == RP_DIR ? add_inode(rp, b, xfs_rp_ino(rp, s)) : KERR_OK;
    }
    return rc;
}

/* The evidence of inodes the scan found bad: theirs to recover. */
static int add_evidence(struct xfs_rp *rp, struct xfs_rp_build *b) {
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < b->g->nrmap; i++) {
        const struct xfs_rmap_rec *r = &b->g->rmap[i];
        uint64_t slot;
        if (xfs_rp_slot_of(rp, r->owner, &slot) && xfs_rp_kind(rp, slot) == RP_BAD) {
            rc = add(rp, b, r->start, r->count, r->owner, r->offset, RP_OWN_EVID);
        }
    }
    return rc;
}

/* ── weighing the records against each other ──────────────────────────── */

static int cmp_u64(uint64_t a, uint64_t b) {
    return a < b ? -1 : (a > b ? 1 : 0);
}

/* The reverse map's key order: start, owner, offset (unwritten aside). */
static bool by_key(const void *pa, const void *pb) {
    const struct xfs_rmap_rec *a = pa, *b = pb;
    int d = cmp_u64(a->start, b->start);
    d = d != 0 ? d : cmp_u64(a->owner, b->owner);
    d = d != 0 ? d : cmp_u64(a->offset & ~XFS_RMAP_OFF_UNWRITTEN, b->offset & ~XFS_RMAP_OFF_UNWRITTEN);
    return d < 0;
}

/* The order the checker merges in: one owner's records by block. */
static bool by_owner(const void *pa, const void *pb) {
    const struct xfs_rmap_rec *a = pa, *b = pb;
    return a->owner != b->owner ? a->owner < b->owner : a->start < b->start;
}

static uint32_t end_of(const struct xfs_rp_owner *o) {
    return o->r.start + o->r.count;
}

/* Whether a sound record overlapping earlier sound ones may: only data
 * over data, and only with reflink. */
static bool sound_overlap_ok(const struct xfs *fs, const struct xfs_rp_owner *o, uint32_t meta_end,
                             uint32_t any_end) {
    if (o->r.start >= any_end) {
        return true;
    }
    return o->kind == RP_OWN_DATA && o->r.start >= meta_end && fs->has_reflink;
}

/* Whether evidence `o` (at `i`) overlaps a sound record it may not: any,
 * without reflink; with it, anything but a sound file's data. Earlier
 * records are summed up by the two ends; later ones are looked at. */
static bool evidence_conflicts(const struct xfs *fs, const struct xfs_rp_build *b, uint32_t i,
                               uint32_t meta_end, uint32_t any_end, uint32_t ev_end) {
    const struct xfs_rp_owner *o = &b->own[i];
    if (o->r.start < meta_end || (!fs->has_reflink && (o->r.start < any_end || o->r.start < ev_end))) {
        return true;
    }
    for (uint32_t j = i + 1u; j < b->nown && b->own[j].r.start < end_of(o); j++) {
        if (b->own[j].kind == RP_OWN_META || (!fs->has_reflink && b->own[j].kind != RP_OWN_GONE)) {
            return true;
        }
    }
    return false;
}

static uint32_t max_u32(uint32_t a, uint32_t b) {
    return a > b ? a : b;
}

/* One sweep in key order: sound overlaps refused, conflicting evidence
 * dropped (marked `RP_OWN_GONE`). */
static int weigh(struct xfs_rp *rp, struct xfs_rp_build *b) {
    uint32_t meta_end = 0, any_end = 0, ev_end = 0;
    for (uint32_t i = 0; i < b->nown; i++) {
        struct xfs_rp_owner *o = &b->own[i];
        if (o->kind == RP_OWN_EVID) {
            if (evidence_conflicts(rp->fs, b, i, meta_end, any_end, ev_end)) {
                o->kind = RP_OWN_GONE;
                b->dropped++;
            } else {
                ev_end = max_u32(ev_end, end_of(o));
            }
            continue;
        }
        if (!sound_overlap_ok(rp->fs, o, meta_end, any_end)) {
            kprintf("xfs: repair: group %u block %u is claimed twice (owner %llu)\n", b->g->agno,
                    o->r.start, (unsigned long long)o->r.owner);
            return xfs_rp_refuse(rp, KERR_NOTSUP, "two sound owners claim one block of a damaged group");
        }
        any_end = max_u32(any_end, end_of(o));
        meta_end = o->kind == RP_OWN_META ? max_u32(meta_end, end_of(o)) : meta_end;
    }
    return KERR_OK;
}

/* Drops the evidence weighed out, then merges each owner's touching
 * records, and leaves the list in key order. */
static void merge(struct xfs_rp_build *b) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < b->nown; i++) {
        if (b->own[i].kind != RP_OWN_GONE) {
            b->own[n++] = b->own[i];
        }
    }
    xfs_rp_sort(b->own, n, sizeof *b->own, by_owner);
    b->nown = 0;
    for (uint32_t i = 0; i < n; i++) {
        struct xfs_rp_owner *last = b->nown > 0 ? &b->own[b->nown - 1u] : NULL;
        if (last != NULL && xfs_rmap_continues(&last->r, &b->own[i].r)) {
            last->r.count += b->own[i].r.count;
        } else {
            b->own[b->nown++] = b->own[i];
        }
    }
    xfs_rp_sort(b->own, b->nown, sizeof *b->own, by_key);
}

int xfs_rp_owners(struct xfs_rp *rp, struct xfs_rp_build *b) {
    int rc;
    b->own = (struct xfs_rp_owner *)(b->scratch + b->used);
    b->nown = 0;
    rc = add_structures(rp, b);
    rc = rc != KERR_OK ? rc : add_inodes(rp, b);
    rc = rc != KERR_OK ? rc : add_evidence(rp, b);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_rp_sort(b->own, b->nown, sizeof *b->own, by_key);
    rc = weigh(rp, b);
    if (rc == KERR_OK) {
        merge(b);
    }
    return rc;
}
