/* Repair, R5: a damaged group's headers and trees made again.
 *
 * From the owner records (xfs_repair_owners.c) everything else of a group
 * follows: free space is what nobody owns (both free-space trees), the
 * reverse map is the owners, the reference counts are where data owners
 * overlap (reflink), the inode trees are the evidence pass's chunk records.
 * Each tree is laid out bottom-up (`xfs_btree_build`) into one run of
 * blocks — the **pool** — cut from the end of the group's largest free
 * extent, so the free-extent count it was sized for does not change:
 *
 *     [ by-block | by-size | reverse map | free list ]  OWN_AG
 *     [ inode | free-inode ]                OWN_INOBT
 *     [ reference count ]                   OWN_REFC
 *
 * and the pool's three records join the reverse map. The AGF, AGI and AGFL
 * are then written whole from the primary superblock's geometry
 * and these counts, with the free list filled from the pool to the depth the
 * writer keeps it at (`xfs_agfl_ensure`) — or left empty in a group too full
 * for it, as such a group already had it.
 *
 * **Planned before written, for every group**: the owners are gathered and
 * weighed and the pool chosen for each damaged group, with nothing written,
 * before any of them is; a refusal (owners that clash, no room) therefore
 * leaves the disk as it was. Then each group is planned again and written,
 * and the superblock's counters are recounted from every group's headers.
 * In check-only mode it stops after the plan, and reports it. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#include <stddef.h>

#define AG_VERSION  1u   /* the AGF's and AGI's version number */
#define AGI_DIRINO  36u  /* u32: unused, null */
#define AGI_IBLOCKS 336u /* u32, inobtcount */
#define AGI_FBLOCKS 340u
#define ALLOC_REC   8u
#define REFC_REC    12u
#define POOL_RECS   3u   /* OWN_AG, OWN_INOBT, OWN_REFC */

/* A group's new trees, in their on-disk bytes, and where they go. */
struct space {
    uint8_t *bno, *cnt, *rmap, *fino, *refc;
    uint32_t n[RP_TREES];
    uint32_t blocks[RP_TREES];
    uint32_t pool;
    uint32_t pool_blocks;
    uint32_t agfl;          /* blocks put on the free list, at the end of the group's part */
    uint64_t freeblks;
    uint32_t longest;
    uint32_t icount, ifree;
    uint32_t root[RP_TREES], levels[RP_TREES];
};

/* ── free space: what nobody owns ─────────────────────────────────────── */

static void put_alloc(uint8_t *rec, uint32_t start, uint32_t count) {
    xfs_put_be32(rec, start);
    xfs_put_be32(rec + 4u, count);
}

/* The gaps between the owners, in block order. */
static int free_space(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    uint32_t at = 0;
    s->bno = xfs_rp_build_take(rp, b, ((uint64_t)b->nown + 1u) * ALLOC_REC);
    if (s->bno == NULL) {
        return KERR_NOMEM;
    }
    for (uint32_t i = 0; i <= b->nown; i++) {
        uint32_t start = i < b->nown ? b->own[i].r.start : b->len;
        if (start > at) {
            put_alloc(s->bno + (uint64_t)s->n[RP_TREE_BNO]++ * ALLOC_REC, at, start - at);
        }
        if (i < b->nown && b->own[i].r.start + b->own[i].r.count > at) {
            at = b->own[i].r.start + b->own[i].r.count;
        }
    }
    s->n[RP_TREE_CNT] = s->n[RP_TREE_BNO];
    return KERR_OK;
}

/* ── reference counts: where data owners overlap ──────────────────────── */

struct edge {
    uint32_t at;
    int32_t delta;
};

static bool edge_before(const void *a, const void *b) {
    return ((const struct edge *)a)->at < ((const struct edge *)b)->at;
}

static bool is_data(const struct xfs_rp_owner *o) {
    return (o->kind == RP_OWN_DATA || o->kind == RP_OWN_EVID) &&
           (o->r.offset & (XFS_RMAP_OFF_ATTR | XFS_RMAP_OFF_BMBT)) == 0;
}

/* Every data record's two ends. */
static struct edge *edges_of(struct xfs_rp *rp, struct xfs_rp_build *b, uint32_t *n) {
    struct edge *e = xfs_rp_build_take(rp, b, (uint64_t)b->nown * 2u * sizeof *e + 8u);
    *n = 0;
    for (uint32_t i = 0; e != NULL && i < b->nown; i++) {
        if (is_data(&b->own[i])) {
            e[(*n)++] = (struct edge){b->own[i].r.start, 1};
            e[(*n)++] = (struct edge){b->own[i].r.start + b->own[i].r.count, -1};
        }
    }
    return e;
}

/* A run of `refs` from `start` to `end`: a record when shared, joined to
 * the last one when it continues it with the same count. */
static void emit_refc(struct space *s, uint32_t start, uint32_t end, int32_t refs) {
    uint8_t *last = s->n[RP_TREE_REFC] > 0 ? s->refc + (s->n[RP_TREE_REFC] - 1u) * REFC_REC : NULL;
    if (refs < 2 || end <= start) {
        return;
    }
    if (last != NULL && xfs_be32(last) + xfs_be32(last + 4u) == start &&
        xfs_be32(last + 8u) == (uint32_t)refs) {
        xfs_put_be32(last + 4u, xfs_be32(last + 4u) + (end - start));
        return;
    }
    last = s->refc + s->n[RP_TREE_REFC]++ * REFC_REC;
    put_alloc(last, start, end - start);
    xfs_put_be32(last + 8u, (uint32_t)refs);
}

static int refcounts(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    uint32_t n;
    int32_t refs = 0;
    struct edge *e = rp->fs->has_reflink ? edges_of(rp, b, &n) : NULL;
    if (!rp->fs->has_reflink) {
        return KERR_OK;
    }
    s->refc = e != NULL ? xfs_rp_build_take(rp, b, (uint64_t)n / 2u * REFC_REC + 8u) : NULL;
    if (s->refc == NULL) {
        return KERR_NOMEM;
    }
    xfs_rp_sort(e, n, sizeof *e, edge_before);
    for (uint32_t i = 0; i < n; i++) {
        if (i > 0 && e[i].at != e[i - 1u].at) {
            emit_refc(s, e[i - 1u].at, e[i].at, refs);
        }
        refs += e[i].delta;
    }
    return KERR_OK;
}

/* ── the inode trees ──────────────────────────────────────────────────── */

static int inode_trees(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    const struct xfs_rp_group *g = b->g;
    s->fino = xfs_rp_build_take(rp, b, (uint64_t)g->nchunks * XFS_INOBT_REC_SIZE + 8u);
    if (s->fino == NULL) {
        return KERR_NOMEM;
    }
    s->n[RP_TREE_INO] = g->nchunks;
    for (uint32_t i = 0; i < g->nchunks; i++) {
        const uint8_t *rec = g->chunks + (uint64_t)i * XFS_INOBT_REC_SIZE;
        uint32_t holes = (uint32_t)__builtin_popcountll(xfs_inobt_holes(rp->fs, rec));
        uint32_t nfree = xfs_inobt_freecount(rp->fs, rec);
        s->icount += XFS_INODES_PER_CHUNK - holes;
        s->ifree += nfree;
        if (nfree > 0 && rp->fs->has_finobt) {
            xfs_copy_bytes(s->fino + (uint64_t)s->n[RP_TREE_FINO]++ * XFS_INOBT_REC_SIZE, rec,
                           XFS_INOBT_REC_SIZE);
        }
    }
    return KERR_OK;
}

/* ── the pool ─────────────────────────────────────────────────────────── */

static uint32_t free_list_need(const struct xfs *fs, const uint32_t *levels);

/* Each tree's blocks for its records (the reverse map's with the pool's
 * own records); none for a tree the filesystem does not have. */
static void size_trees(struct xfs_rp *rp, const struct xfs_rp_build *b, struct space *s) {
    uint32_t levels[RP_TREES] = {0};
    s->n[RP_TREE_RMAP] = b->nown + (rp->fs->has_reflink ? POOL_RECS : POOL_RECS - 1u);
    s->pool_blocks = 0;
    for (uint32_t t = 0; t < RP_TREES; t++) {
        struct xfs_btree_cur cur;
        xfs_rp_tree_cursor(rp->fs, (enum xfs_rp_tree)t, b->g->agno, &cur);
        s->blocks[t] = xfs_rp_tree_present(rp->fs, (enum xfs_rp_tree)t)
                           ? xfs_btree_build_blocks(rp->fs, cur.ops, s->n[t], &levels[t])
                           : 0;
        s->pool_blocks += s->blocks[t];
    }
    s->agfl = free_list_need(rp->fs, levels);
    s->pool_blocks += s->agfl;
}

/* What the writer keeps on the free list before it changes the group's
 * trees (xfs_agfl.c: every level of each of them split, and a new root),
 * for trees of these heights. */
static uint32_t free_list_need(const struct xfs *fs, const uint32_t *levels) {
    uint32_t need = 2u * (levels[RP_TREE_BNO] + 1u) + 2u * (levels[RP_TREE_CNT] + 1u) +
                    (fs->has_rmapbt ? 2u * (levels[RP_TREE_RMAP] + 1u) : 0u);
    uint32_t ring = (fs->sectsize - XFS_AGFL_BNO) / 4u;
    return need < ring / 2u ? need : ring / 2u;
}

/* The free extent the pool is cut from: the largest longer than it. */
static uint8_t *pool_source(const struct space *s) {
    uint8_t *best = NULL;
    for (uint32_t i = 0; i < s->n[RP_TREE_BNO]; i++) {
        uint8_t *rec = s->bno + (uint64_t)i * ALLOC_REC;
        if (xfs_be32(rec + 4u) > s->pool_blocks &&
            (best == NULL || xfs_be32(rec + 4u) > xfs_be32(best + 4u))) {
            best = rec;
        }
    }
    return best;
}

/* A group too full for the whole free list beside its trees: as many of
 * its blocks as the longest free extent holds past them (none, at worst —
 * the writer tops the list up before it next changes the group). */
static void shorten_free_list(struct space *s) {
    uint32_t trees = s->pool_blocks - s->agfl, longest = 0;
    for (uint32_t i = 0; i < s->n[RP_TREE_BNO]; i++) {
        uint32_t len = xfs_be32(s->bno + (uint64_t)i * ALLOC_REC + 4u);
        longest = len > longest ? len : longest;
    }
    s->agfl = longest > trees + 1u ? longest - trees - 1u : 0u;
    s->agfl = s->agfl < s->pool_blocks - trees ? s->agfl : s->pool_blocks - trees;
    s->pool_blocks = trees + s->agfl;
}

/* The pool cut from the end of the largest free extent longer than it, so
 * no free extent disappears; then the totals the AGF records. */
static int place_pool(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    uint8_t *best = pool_source(s);
    if (best == NULL && s->agfl > 0) {
        shorten_free_list(s); /* a nearly full group: as much of the list as fits */
        best = pool_source(s);
    }
    if (best == NULL) {
        kprintf("xfs: repair: group %u has no free run of %u blocks for its trees\n", b->g->agno,
                s->pool_blocks + 1u);
        return xfs_rp_refuse(rp, KERR_NOSPC, "a damaged group has no room to rebuild its trees");
    }
    xfs_put_be32(best + 4u, xfs_be32(best + 4u) - s->pool_blocks);
    s->pool = xfs_be32(best) + xfs_be32(best + 4u);
    for (uint32_t i = 0; i < s->n[RP_TREE_BNO]; i++) {
        uint32_t len = xfs_be32(s->bno + (uint64_t)i * ALLOC_REC + 4u);
        s->freeblks += len;
        s->longest = len > s->longest ? len : s->longest;
    }
    return KERR_OK;
}

static bool by_size(const void *a, const void *b) {
    uint32_t x = xfs_be32((const uint8_t *)a + 4u), y = xfs_be32((const uint8_t *)b + 4u);
    return x != y ? x < y : xfs_be32(a) < xfs_be32(b);
}

static int by_size_tree(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    s->cnt = xfs_rp_build_take(rp, b, (uint64_t)s->n[RP_TREE_BNO] * ALLOC_REC + 8u);
    if (s->cnt == NULL) {
        return KERR_NOMEM;
    }
    xfs_copy_bytes(s->cnt, s->bno, s->n[RP_TREE_BNO] * ALLOC_REC);
    xfs_rp_sort(s->cnt, s->n[RP_TREE_CNT], ALLOC_REC, by_size);
    return KERR_OK;
}

/* The group's own trees' blocks: both free-space trees and the reverse map. */
static uint32_t ag_trees(const struct space *s) {
    return s->blocks[RP_TREE_BNO] + s->blocks[RP_TREE_CNT] + s->blocks[RP_TREE_RMAP];
}

/* The pool's own records: the group's trees, the inode trees, the
 * reference-count tree, in that order within it. */
static uint32_t pool_records(const struct xfs *fs, const struct space *s, struct xfs_rmap_rec *r) {
    uint32_t ag = ag_trees(s) + s->agfl;
    uint32_t ino = s->blocks[RP_TREE_INO] + s->blocks[RP_TREE_FINO];
    r[0] = (struct xfs_rmap_rec){s->pool, ag, XFS_RMAP_OWN_AG, 0};
    r[1] = (struct xfs_rmap_rec){s->pool + ag, ino, XFS_RMAP_OWN_INOBT, 0};
    r[2] = (struct xfs_rmap_rec){s->pool + ag + ino, s->blocks[RP_TREE_REFC], XFS_RMAP_OWN_REFC, 0};
    return fs->has_reflink ? POOL_RECS : POOL_RECS - 1u;
}

/* The reverse map's records: the owners and the pool's, merged in key
 * order (the pool lies in free space, so it never shares a start). */
static int rmap_records(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    struct xfs_rmap_rec pool[POOL_RECS];
    uint32_t np = pool_records(rp->fs, s, pool), i = 0, k = 0;
    s->rmap = xfs_rp_build_take(rp, b, (uint64_t)s->n[RP_TREE_RMAP] * XFS_RMAP_REC_SIZE + 8u);
    if (s->rmap == NULL) {
        return KERR_NOMEM;
    }
    for (uint32_t out = 0; out < s->n[RP_TREE_RMAP]; out++) {
        bool own = k >= np || (i < b->nown && b->own[i].r.start < pool[k].start);
        xfs_rmap_rec_pack(s->rmap + (uint64_t)out * XFS_RMAP_REC_SIZE, own ? &b->own[i++].r : &pool[k++]);
    }
    return KERR_OK;
}

/* Everything about one group short of writing it. */
static int plan_group(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    int rc = xfs_rp_owners(rp, b);
    rc = rc != KERR_OK ? rc : free_space(rp, b, s);
    rc = rc != KERR_OK ? rc : refcounts(rp, b, s);
    rc = rc != KERR_OK ? rc : inode_trees(rp, b, s);
    if (rc == KERR_OK) {
        size_trees(rp, b, s);
        rc = place_pool(rp, b, s);
    }
    rc = rc != KERR_OK ? rc : by_size_tree(rp, b, s);
    rc = rc != KERR_OK || !rp->fs->has_rmapbt ? rc : rmap_records(rp, b, s);
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "a damaged group's rebuild could not be planned")
               : rc;
}

/* ── writing ──────────────────────────────────────────────────────────── */

static const uint8_t *records_of(const struct space *s, enum xfs_rp_tree t, const uint8_t *ino) {
    switch (t) {
    case RP_TREE_BNO: return s->bno;
    case RP_TREE_CNT: return s->cnt;
    case RP_TREE_RMAP: return s->rmap;
    case RP_TREE_REFC: return s->refc;
    case RP_TREE_INO: return ino;
    default: return s->fino;
    }
}

/* Every tree laid into its place in the pool, in the pool's order. */
static int build_trees(struct xfs_rp *rp, const struct xfs_rp_group *g, struct space *s) {
    static const enum xfs_rp_tree order[RP_TREES] = {RP_TREE_BNO, RP_TREE_CNT, RP_TREE_RMAP,
                                                     RP_TREE_INO, RP_TREE_FINO, RP_TREE_REFC};
    uint32_t at = s->pool;
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < RP_TREES; i++) {
        enum xfs_rp_tree t = order[i];
        struct xfs_btree_cur cur;
        if (!xfs_rp_tree_present(rp->fs, t)) {
            continue;
        }
        xfs_rp_tree_cursor(rp->fs, t, g->agno, &cur);
        rc = xfs_btree_build(&cur, records_of(s, t, g->chunks), s->n[t], at);
        s->root[t] = cur.root;
        s->levels[t] = cur.levels;
        at += s->blocks[t] + (t == RP_TREE_RMAP ? s->agfl : 0u); /* the free list follows the group's trees */
    }
    return rc;
}

/* A header sector, zeroed, with the fields every one carries. */
static int header_start(struct xfs *fs, uint32_t agno, uint32_t sector, uint32_t magic,
                        struct bbuf **b, uint8_t **at) {
    int rc = xfs_group_header(fs, agno, sector, b, at);
    if (rc != KERR_OK) {
        return rc;
    }
    for (uint32_t i = 0; i < fs->sectsize; i++) {
        (*at)[i] = 0;
    }
    xfs_put_be32(*at, magic);
    return KERR_OK;
}

static void header_done(struct xfs *fs, struct bbuf *b, uint8_t *at, uint32_t crc_off) {
    xfs_reseal(fs, at, fs->sectsize, crc_off);
    bcache_dirty(b);
    bcache_put(fs->cache, b);
}

static void put_root(uint8_t *hdr, uint32_t root_off, uint32_t level_off, const struct space *s,
                     enum xfs_rp_tree t) {
    xfs_put_be32(hdr + root_off, s->root[t]);
    xfs_put_be32(hdr + level_off, s->levels[t]);
}

/* The AGF: the roots, the free space, an empty free list. */
static int write_agf(struct xfs *fs, const struct xfs_rp_build *b, const struct space *s) {
    struct bbuf *bb;
    uint8_t *agf;
    int rc = header_start(fs, b->g->agno, XFS_AGF_SECTOR, XFS_AGF_MAGIC, &bb, &agf);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_put_be32(agf + 4u, AG_VERSION);
    xfs_put_be32(agf + XFS_AGF_SEQNO, b->g->agno);
    xfs_put_be32(agf + XFS_AGF_LENGTH, b->len);
    put_root(agf, XFS_AGF_ROOTS, XFS_AGF_LEVELS, s, RP_TREE_BNO);
    put_root(agf, XFS_AGF_ROOTS + 4u, XFS_AGF_LEVELS + 4u, s, RP_TREE_CNT);
    put_root(agf, XFS_AGF_ROOTS + 8u, XFS_AGF_LEVELS + 8u, s, RP_TREE_RMAP);
    put_root(agf, XFS_AGF_REFC_ROOT, XFS_AGF_REFC_LEVEL, s, RP_TREE_REFC);
    xfs_put_be32(agf + XFS_AGF_FLLAST, s->agfl > 0 ? s->agfl - 1u : (fs->sectsize - XFS_AGFL_BNO) / 4u - 1u);
    xfs_put_be32(agf + XFS_AGF_FLCOUNT, s->agfl);
    xfs_put_be32(agf + XFS_AGF_FREEBLKS, (uint32_t)s->freeblks);
    xfs_put_be32(agf + XFS_AGF_LONGEST, s->longest);
    xfs_put_be32(agf + XFS_AGF_BTREEBLKS, s->blocks[RP_TREE_BNO] + s->blocks[RP_TREE_CNT] - 2u +
                                              (fs->has_rmapbt ? s->blocks[RP_TREE_RMAP] - 1u : 0u));
    xfs_copy_bytes(agf + XFS_AGF_UUID, fs->uuid, 16u);
    xfs_put_be32(agf + XFS_AGF_RMAP_BLOCKS, s->blocks[RP_TREE_RMAP]);
    xfs_put_be32(agf + XFS_AGF_REFC_BLOCKS, s->blocks[RP_TREE_REFC]);
    header_done(fs, bb, agf, XFS_AGF_CRC);
    return KERR_OK;
}

/* The AGI's unlinked lists, UUID, and what v5 features add: the
 * free-inode tree's root and the trees' block counts. */
static void put_agi_v5(const struct xfs *fs, uint8_t *agi, const struct xfs_rp_group *g,
                       const struct space *s) {
    for (uint32_t i = 0; i < XFS_AGI_UNLINKED_BUCKETS; i++) {
        xfs_put_be32(agi + XFS_AGI_UNLINKED + i * 4u, g->keep_unlinked ? g->unlinked[i] : XFS_NULL_AGINO);
    }
    xfs_copy_bytes(agi + XFS_AGI_UUID, fs->uuid, 16u);
    if (fs->has_finobt) {
        put_root(agi, XFS_AGI_FREE_ROOT, XFS_AGI_FREE_LEVEL, s, RP_TREE_FINO);
    }
    if (fs->inobt_counts) {
        xfs_put_be32(agi + AGI_IBLOCKS, s->blocks[RP_TREE_INO]);
        xfs_put_be32(agi + AGI_FBLOCKS, s->blocks[RP_TREE_FINO]);
    }
}

/* The AGI: both inode trees, the counts, the unlinked lists (kept from a
 * sound AGI, empty otherwise). */
static int write_agi(struct xfs *fs, const struct xfs_rp_build *b, const struct space *s) {
    struct bbuf *bb;
    uint8_t *agi;
    int rc = header_start(fs, b->g->agno, XFS_AGI_SECTOR, XFS_AGI_MAGIC, &bb, &agi);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_put_be32(agi + 4u, AG_VERSION);
    xfs_put_be32(agi + XFS_AGI_SEQNO, b->g->agno);
    xfs_put_be32(agi + XFS_AGI_LENGTH, b->len);
    xfs_put_be32(agi + XFS_AGI_COUNT, s->icount);
    put_root(agi, XFS_AGI_ROOT, XFS_AGI_LEVEL, s, RP_TREE_INO);
    xfs_put_be32(agi + XFS_AGI_FREECOUNT, s->ifree);
    xfs_put_be32(agi + XFS_AGI_NEWINO, XFS_NULL_AGINO);
    xfs_put_be32(agi + AGI_DIRINO, XFS_NULL_AGINO);
    put_agi_v5(fs, agi, b->g, s);
    header_done(fs, bb, agi, XFS_AGI_CRC);
    return KERR_OK;
}

/* The free list: the pool's blocks for it in the first slots, the rest null. */
static int write_agfl(struct xfs *fs, uint32_t agno, const struct space *s) {
    struct bbuf *bb;
    uint8_t *agfl;
    int rc = header_start(fs, agno, XFS_AGFL_SECTOR, XFS_AGFL_MAGIC, &bb, &agfl);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_put_be32(agfl + XFS_AGFL_SEQNO, agno);
    xfs_copy_bytes(agfl + XFS_AGFL_UUID, fs->uuid, 16u);
    for (uint32_t i = 0; XFS_AGFL_BNO + i * 4u + 4u <= fs->sectsize; i++) {
        xfs_put_be32(agfl + XFS_AGFL_BNO + i * 4u,
                     i < s->agfl ? s->pool + ag_trees(s) + i : XFS_NULL_AGBNO);
    }
    header_done(fs, bb, agfl, XFS_AGFL_CRC);
    return KERR_OK;
}

/* The free list topped up by the writer's own path, from anywhere in the
 * group; a group with too little free space for it is left as it is —
 * sound, but the writer will say NOSPC there until something is freed. */
static int top_up(struct xfs *fs, uint32_t agno) {
    int rc = xfs_agfl_ensure(fs, agno);
    if (rc == KERR_NOSPC) {
        kprintf("xfs: repair: group %u is too full to fill its free list\n", agno);
        return KERR_OK;
    }
    return rc;
}

static int write_group(struct xfs_rp *rp, struct xfs_rp_build *b, struct space *s) {
    struct xfs *fs = rp->fs;
    int rc = build_trees(rp, b->g, s);
    rc = rc != KERR_OK ? rc : write_agf(fs, b, s);
    rc = rc != KERR_OK ? rc : write_agi(fs, b, s);
    rc = rc != KERR_OK ? rc : write_agfl(fs, b->g->agno, s);
    b->g->rebuilt = rc == KERR_OK;
    rc = rc != KERR_OK ? rc : top_up(fs, b->g->agno);
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "writing a rebuilt group failed")
               : rc;
}

/* ── the pass ─────────────────────────────────────────────────────────── */

static void report_plan(const struct xfs_rp *rp, const struct xfs_rp_build *b,
                        const struct space *s) {
    kprintf("xfs: repair: group %u %s: %u owner records, %u free extents (%llu blocks, longest "
            "%u), %u chunks (%u inodes, %u free), %u shared runs, %u evidence records dropped; "
            "trees in %u blocks at %u\n", b->g->agno,
            rp->o->check_only ? "would be rebuilt" : "rebuilt", b->nown, s->n[RP_TREE_BNO],
            (unsigned long long)s->freeblks, s->longest, s->n[RP_TREE_INO], s->icount, s->ifree,
            s->n[RP_TREE_REFC], b->dropped, s->pool_blocks, s->pool);
}

/* One group planned — and written, when `write` — over a fresh scratch. */
static int one_group(struct xfs_rp *rp, struct xfs_rp_group *g, bool write) {
    struct xfs_rp_build b = {.g = g, .len = xfs_rp_group_length(rp->fs, g->agno),
                             .scratch = (uint8_t *)rp->ext,
                             .room = (uint64_t)rp->ext_cap * sizeof *rp->ext};
    struct space s = {0};
    int rc = plan_group(rp, &b, &s);
    for (uint32_t i = 0; rc == KERR_OK && i < b.nown; i++) {
        rp->r->records_salvaged += b.own[i].kind == RP_OWN_EVID ? 1u : 0u;
    }
    rc = rc != KERR_OK || !write ? rc : write_group(rp, &b, &s);
    if (rc == KERR_OK && (write || rp->o->check_only)) {
        report_plan(rp, &b, &s);
        rp->r->groups_rebuilt++;
    }
    return rc;
}

/* Planned for all first (nothing written), then each written. */
int xfs_rp_rebuild(struct xfs_rp *rp) {
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < rp->ngroups; i++) {
        rc = one_group(rp, &rp->groups[i], false);
    }
    if (rc != KERR_OK || rp->o->check_only || rp->ngroups == 0) {
        return rc;
    }
    rp->r->records_salvaged = 0;
    rc = xfs_rp_will_write(rp);
    for (uint32_t i = 0; rc == KERR_OK && i < rp->ngroups; i++) {
        rc = one_group(rp, &rp->groups[i], true);
    }
    rc = rc != KERR_OK ? rc : xfs_recount_summary(rp->fs);
    return rc != KERR_OK ? rc : xfs_flush(rp->fs);
}
