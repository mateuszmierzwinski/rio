/* Repair, R5: what a damaged group still says about itself.
 *
 * A rebuild needs two things of a group whose headers or trees failed: its
 * inode chunks (which blocks are inodes, which inodes are in use) and the
 * reverse-map records of inodes that turn out bad — the only record of a
 * dead file's blocks, which R3 recovers from. **Each is taken from the most
 * trustworthy place that still holds**:
 *
 *   - chunks: the inode tree, when the AGI and the tree are sound (exact);
 *     otherwise the group is scanned for inode blocks, and an inode is in use
 *     when it says so (a mode) — or, when it is not an inode any more, when
 *     some reverse map still names it as an owner (it had blocks, so it was
 *     a file). An unclaimed one is free. A chunk with nothing in use is
 *     dropped: nothing can name its inodes, and its blocks become free;
 *   - reverse map: the tree from the AGF's root, when that holds; otherwise
 *     the group is scanned for its reverse-map blocks, and a node found there
 *     is tried as the lost root — a tree that walks whole from it is used;
 *     with no such root, the leaves alone, where a stale leaf (one the tree
 *     let go) can disagree with a live one: an owner whose records then
 *     overlap is **given up rather than guessed** — its blocks are reported
 *     unfound, not recovered with another file's bytes. No blocks at all:
 *     the map is lost, and a dead inode's blocks in this group cannot be
 *     found.
 *
 * Only inode-owned records are kept: the structures' are recomputed. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#include <stddef.h>

#define RP_LEAF_SHARE  8u  /* a scan's leaf records may take this fraction of the arena */
#define RP_CHUNK_SHARE 16u /* and its chunks this one */

/* ── from the trees, when they hold ───────────────────────────────────── */

struct chunk_copy {
    struct xfs_rp_group *g;
    uint32_t cap;
};

static int copy_chunk(void *self, const uint8_t *rec) {
    struct chunk_copy *c = self;
    if (c->g->nchunks >= c->cap) {
        return KERR_IO; /* the tree changed between the two walks */
    }
    xfs_copy_bytes(c->g->chunks + (uint64_t)c->g->nchunks++ * XFS_INOBT_REC_SIZE, rec,
                   XFS_INOBT_REC_SIZE);
    return KERR_OK;
}

/* The sound AGI's unlinked lists, kept through the rebuild. */
static void keep_unlinked(struct xfs_rp *rp, struct xfs_rp_group *g) {
    struct bbuf *b;
    uint8_t *agi;
    if (xfs_agi_get(rp->fs, g->agno, &b, &agi) != KERR_OK) {
        return;
    }
    for (uint32_t i = 0; i < XFS_AGI_UNLINKED_BUCKETS; i++) {
        g->unlinked[i] = xfs_be32(agi + XFS_AGI_UNLINKED + i * 4u);
    }
    g->keep_unlinked = true;
    bcache_put(rp->fs->cache, b);
}

static int chunks_from_tree(struct xfs_rp *rp, struct xfs_rp_group *g) {
    uint64_t n;
    int rc = xfs_rp_tree_walk(rp->fs, RP_TREE_INO, g->agno, &n);
    struct chunk_copy c = {g, (uint32_t)n};
    g->chunks = rc == KERR_OK ? xfs_rp_carve(rp, n * XFS_INOBT_REC_SIZE + 8u) : NULL;
    if (g->chunks == NULL) {
        rp->r->arena_needed = rp->o->arena_bytes + n * XFS_INOBT_REC_SIZE + 4096u;
        return rc != KERR_OK ? rc : xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold a group's chunks");
    }
    rc = xfs_inobt_each(rp->fs, g->agno, copy_chunk, &c);
    g->chunks_exact = rc == KERR_OK;
    keep_unlinked(rp, g);
    return rc;
}

struct rmap_copy {
    struct xfs_rp_group *g;
    uint32_t cap;
    uint32_t len; /* the group's: a record past it is not believed */
};

static int copy_rmap(void *self, uint32_t agno, const struct xfs_rmap_rec *r) {
    struct rmap_copy *c = self;
    (void)agno;
    if (r->owner >= XFS_RMAP_OWN_MIN || r->count == 0 || r->start >= c->len ||
        r->count > c->len - r->start) {
        return KERR_OK;
    }
    if (c->g->nrmap >= c->cap) {
        return KERR_IO;
    }
    c->g->rmap[c->g->nrmap++] = *r;
    return KERR_OK;
}

/* The same through a raw cursor at a root the AGF no longer names. */
static int copy_rmap_rec(void *self, const uint8_t *rec) {
    struct xfs_rmap_rec r;
    xfs_rmap_rec_unpack(rec, &r);
    return copy_rmap(self, 0, &r);
}

static int count_rec(void *self, const uint8_t *rec) {
    (void)rec;
    (*(uint64_t *)self)++;
    return KERR_OK;
}

/* Room for `n` records of group `g`. */
static int carve_rmap(struct xfs_rp *rp, struct xfs_rp_group *g, uint64_t n) {
    g->rmap = xfs_rp_carve(rp, n * sizeof(struct xfs_rmap_rec) + 8u);
    if (g->rmap == NULL) {
        rp->r->arena_needed = rp->o->arena_bytes + n * sizeof(struct xfs_rmap_rec) + 4096u;
        return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold a group's reverse map");
    }
    return KERR_OK;
}

static int rmap_from_tree(struct xfs_rp *rp, struct xfs_rp_group *g, uint64_t n) {
    struct rmap_copy c = {g, (uint32_t)n, xfs_rp_group_length(rp->fs, g->agno)};
    int rc = carve_rmap(rp, g, n);
    rc = rc != KERR_OK ? rc : xfs_rmap_each(rp->fs, g->agno, copy_rmap, &c);
    g->rmap_exact = rc == KERR_OK;
    return rc;
}

/* ── from a scan, when they do not ────────────────────────────────────── */

/* Whether the tree from candidate root `i` walks whole; its record count. */
static bool root_walks(struct xfs_rp *rp, uint32_t agno, const struct xfs_rp_scan_out *o,
                       uint32_t i, uint64_t *n) {
    struct xfs_btree_cur cur;
    xfs_rp_tree_cursor(rp->fs, RP_TREE_RMAP, agno, &cur);
    cur.root = o->root[i];
    cur.levels = o->root_level[i] + 1u;
    *n = 0;
    return xfs_btree_each(&cur, count_rec, n) == KERR_OK;
}

/* The lost root: of the nodes found that a whole tree walks from, the
 * highest, and of those the one with most records (a stale node the tree
 * let go reaches only part of it). True when one was found and used. */
static bool rmap_from_root(struct xfs_rp *rp, struct xfs_rp_group *g,
                           const struct xfs_rp_scan_out *o) {
    struct xfs_btree_cur cur;
    struct rmap_copy c = {g, 0, xfs_rp_group_length(rp->fs, g->agno)};
    uint32_t best = o->nroots;
    uint64_t most = 0, n;
    for (uint32_t i = 0; i < o->nroots; i++) {
        if (root_walks(rp, g->agno, o, i, &n) &&
            (best == o->nroots || o->root_level[i] > o->root_level[best] ||
             (o->root_level[i] == o->root_level[best] && n > most))) {
            best = i;
            most = n;
        }
    }
    if (best == o->nroots || carve_rmap(rp, g, most) != KERR_OK) {
        return false;
    }
    xfs_rp_tree_cursor(rp->fs, RP_TREE_RMAP, g->agno, &cur);
    cur.root = o->root[best];
    cur.levels = o->root_level[best] + 1u;
    c.cap = (uint32_t)most;
    g->rmap_exact = xfs_btree_each(&cur, copy_rmap_rec, &c) == KERR_OK;
    kprintf("xfs: repair: group %u: the reverse map's lost root found at block %u "
            "(height %u, %llu records)\n", g->agno, o->root[best], o->root_level[best] + 1u,
            (unsigned long long)most);
    return g->rmap_exact;
}

/* Record order for weighing leaves: owner, then file offset. */
static bool by_owner(const void *a, const void *b) {
    const struct xfs_rmap_rec *x = a, *y = b;
    if (x->owner != y->owner) {
        return x->owner < y->owner;
    }
    return (x->offset & XFS_RMAP_OFF_MASK) < (y->offset & XFS_RMAP_OFF_MASK);
}

static bool same_rec(const struct xfs_rmap_rec *a, const struct xfs_rmap_rec *b) {
    return a->start == b->start && a->count == b->count && a->owner == b->owner &&
           a->offset == b->offset;
}

/* Whether two records of one owner claim one place in its file. */
static bool offsets_clash(const struct xfs_rmap_rec *a, const struct xfs_rmap_rec *b) {
    uint64_t af = a->offset & ~XFS_RMAP_OFF_MASK, bf = b->offset & ~XFS_RMAP_OFF_MASK;
    uint64_t ao = a->offset & XFS_RMAP_OFF_MASK, bo = b->offset & XFS_RMAP_OFF_MASK;
    bool tree = ((af | bf) & XFS_RMAP_OFF_BMBT) != 0;
    return (af & XFS_RMAP_OFF_ATTR) == (bf & XFS_RMAP_OFF_ATTR) && !tree && ao + a->count > bo;
}

/* Drops owner `owner`'s records from `[from, n)` of the sorted list;
 * where the next owner starts. */
static uint32_t skip_owner(const struct xfs_rmap_rec *r, uint32_t from, uint32_t n) {
    uint32_t i = from;
    while (i < n && r[i].owner == r[from].owner) {
        i++;
    }
    return i;
}

/* One owner's leaf records, deduplicated, kept only when none of them
 * clash; how many were written at `out`. */
static uint32_t weigh_owner(struct xfs_rmap_rec *r, uint32_t from, uint32_t end, uint32_t out) {
    uint32_t kept = out;
    for (uint32_t i = from; i < end; i++) {
        if (i > from && same_rec(&r[i - 1u], &r[i])) {
            continue;
        }
        if (kept > out && offsets_clash(&r[kept - 1u], &r[i])) {
            kprintf("xfs: repair: inode %llu: reverse-map leaves found disagree about its "
                    "blocks; given up, not guessed\n", (unsigned long long)r[i].owner);
            return 0;
        }
        r[kept++] = r[i];
    }
    return kept - out;
}

/* The leaves alone: every owner whose records agree with each other. */
static void rmap_from_leaves(struct xfs_rp *rp, struct xfs_rp_group *g, struct xfs_rp_scan_out *o) {
    uint32_t out = 0;
    xfs_rp_sort(o->leaf, o->nleaf, sizeof *o->leaf, by_owner);
    for (uint32_t i = 0; i < o->nleaf;) {
        uint32_t end = skip_owner(o->leaf, i, o->nleaf);
        out += weigh_owner(o->leaf, i, end, out);
        i = end;
    }
    g->rmap = o->leaf;
    g->nrmap = out;
    kprintf("xfs: repair: group %u: no root found; %u inode records from %llu reverse-map "
            "blocks found by scanning\n", g->agno, out, (unsigned long long)o->rmap_blocks);
    (void)rp;
}

/* The scan's lists, sized from what the arena has left. */
static int carve_scan(struct xfs_rp *rp, struct xfs_rp_scan_out *o) {
    uint64_t leaf_cap = rp->arena_left / RP_LEAF_SHARE / sizeof(struct xfs_rmap_rec);
    uint64_t chunk_cap = rp->arena_left / RP_CHUNK_SHARE / sizeof(struct xfs_rp_found_chunk);
    o->leaf_cap = (uint32_t)(leaf_cap > 0xfffffu ? 0xfffffu : leaf_cap);
    o->chunk_cap = (uint32_t)(chunk_cap > 0xfffffu ? 0xfffffu : chunk_cap);
    o->leaf = o->want_rmap ? xfs_rp_carve(rp, (uint64_t)o->leaf_cap * sizeof *o->leaf) : NULL;
    o->chunk = o->want_chunks ? xfs_rp_carve(rp, (uint64_t)o->chunk_cap * sizeof *o->chunk) : NULL;
    return KERR_OK;
}

/* ── each damaged group ───────────────────────────────────────────────── */

/* Whether the group's own reverse map can be read from its AGF's root. */
static bool rmap_tree_holds(struct xfs_rp *rp, const struct xfs_rp_group *g, uint64_t *n) {
    return (g->faults & RP_GF_AGF) == 0 &&
           xfs_rp_tree_walk(rp->fs, RP_TREE_RMAP, g->agno, n) == KERR_OK;
}

/* Scanned chunks kept raw until every reverse map has been asked who was
 * in use (`finish_chunks`); remembered per group here. */
struct pending {
    struct xfs_rp_found_chunk *chunk;
    uint32_t n;
};

static int scan(struct xfs_rp *rp, struct xfs_rp_group *g, struct xfs_rp_scan_out *o,
                struct pending *p) {
    int rc = carve_scan(rp, o);
    rc = rc != KERR_OK ? rc : xfs_rp_scan_group(rp, g->agno, xfs_rp_group_length(rp->fs, g->agno), o);
    if (rc == KERR_OK && o->overflow) {
        rp->r->arena_needed = rp->o->arena_bytes * 2u;
        rc = xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold what a group scan found");
    }
    p->chunk = o->chunk;
    p->n = o->nchunks;
    rp->r->chunks_found += o->want_chunks ? o->nchunks : 0u;
    return rc;
}

/* The reverse map from the scan: a root, or the leaves, or nothing. */
static void rmap_from_scan(struct xfs_rp *rp, struct xfs_rp_group *g, struct xfs_rp_scan_out *o) {
    if (rmap_from_root(rp, g, o)) {
        return;
    }
    if (o->rmap_blocks == 0) {
        g->rmap_lost = true;
        kprintf("xfs: repair: group %u: no reverse-map block found: a dead inode's blocks "
                "here cannot be found\n", g->agno);
        return;
    }
    rmap_from_leaves(rp, g, o);
}

static int gather(struct xfs_rp *rp, struct xfs_rp_group *g, struct pending *p) {
    struct xfs_rp_scan_out o = {0};
    uint64_t n = 0;
    int rc = KERR_OK;
    bool exact_rmap = rp->fs->has_rmapbt && rmap_tree_holds(rp, g, &n);
    o.want_chunks = (g->faults & (RP_GF_AGI | RP_GF_INODE)) != 0;
    o.want_rmap = rp->fs->has_rmapbt && !exact_rmap;
    g->rmap_lost = !rp->fs->has_rmapbt;
    rc = o.want_chunks ? KERR_OK : chunks_from_tree(rp, g);
    rc = rc != KERR_OK || !exact_rmap ? rc : rmap_from_tree(rp, g, n);
    if (rc == KERR_OK && (o.want_chunks || o.want_rmap)) {
        rc = scan(rp, g, &o, p);
    }
    if (rc == KERR_OK && o.want_rmap) {
        rmap_from_scan(rp, g, &o);
    }
    return rc;
}

/* ── who was in use: the inodes a scan found that are not inodes ──────── */

/* The dead inodes of the scanned chunks: present, not valid. Sorted, as
 * chunks arrive in inode order and groups in group order. */
struct claims {
    uint64_t *ino;
    uint8_t *claimed;
    uint32_t n;
};

static uint64_t chunk_ino(const struct xfs *fs, uint32_t agno, uint32_t agino) {
    return ((uint64_t)agno << (fs->agblklog + fs->inopblog)) | agino;
}

static uint32_t dead_count(const struct pending *p, uint32_t ngroups) {
    uint32_t n = 0;
    for (uint32_t gi = 0; gi < ngroups; gi++) {
        for (uint32_t c = 0; c < p[gi].n; c++) {
            n += (uint32_t)__builtin_popcountll(p[gi].chunk[c].present & ~p[gi].chunk[c].valid);
        }
    }
    return n;
}

static int list_dead(struct xfs_rp *rp, const struct pending *p, struct claims *cl) {
    uint32_t n = dead_count(p, rp->ngroups);
    cl->ino = xfs_rp_carve(rp, (uint64_t)n * 8u + 8u);
    cl->claimed = xfs_rp_carve(rp, n + 8u);
    if (cl->ino == NULL || cl->claimed == NULL) {
        rp->r->arena_needed = rp->o->arena_bytes + (uint64_t)n * 9u + 4096u;
        return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold the dead inodes found");
    }
    for (uint32_t gi = 0; gi < rp->ngroups; gi++) {
        for (uint32_t c = 0; c < p[gi].n; c++) {
            uint64_t dead = p[gi].chunk[c].present & ~p[gi].chunk[c].valid;
            for (uint32_t i = 0; i < XFS_INODES_PER_CHUNK; i++) {
                if ((dead >> i) & 1u) {
                    cl->ino[cl->n++] = chunk_ino(rp->fs, rp->groups[gi].agno,
                                                 p[gi].chunk[c].startino + i);
                }
            }
        }
    }
    return KERR_OK;
}

static void claim(struct claims *cl, uint64_t owner) {
    uint32_t lo = 0, hi = cl->n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (cl->ino[mid] == owner) {
            cl->claimed[mid] = 1u;
            return;
        }
        if (cl->ino[mid] < owner) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
}

static int claim_record(void *self, uint32_t agno, const struct xfs_rmap_rec *r) {
    (void)agno;
    claim(self, r->owner);
    return KERR_OK;
}

static bool claimed(const struct claims *cl, uint64_t ino) {
    for (uint32_t lo = 0, hi = cl->n; lo < hi;) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (cl->ino[mid] == ino) {
            return cl->claimed[mid] != 0;
        }
        lo = cl->ino[mid] < ino ? mid + 1u : lo;
        hi = cl->ino[mid] < ino ? hi : mid;
    }
    return false;
}

/* Every reverse map asked: the damaged groups' evidence, and every sound
 * group's own tree (a dead file's blocks may all be in another group). */
static int ask_every_map(struct xfs_rp *rp, struct claims *cl) {
    int rc = KERR_OK;
    for (uint32_t agno = 0; rc == KERR_OK && cl->n > 0 && agno < rp->fs->agcount; agno++) {
        rc = xfs_rp_rmap_each(rp, agno, claim_record, cl);
    }
    return rc;
}

/* ── the scanned chunks as inode-tree records ─────────────────────────── */

/* The hole mask: every four-inode group none of whose inodes is in an
 * inode block (a sparse chunk's absent part). Without sparse inodes a
 * chunk is whole: a block of it with no inode left in it is still inodes. */
static uint16_t holes_of(const struct xfs *fs, uint64_t present) {
    uint16_t holes = 0;
    for (uint32_t bit = 0; fs->sparse_inodes && bit < 16u; bit++) {
        holes |= ((present >> (bit * 4u)) & 0xfu) == 0 ? (uint16_t)(1u << bit) : 0u;
    }
    return holes;
}

/* The inodes a hole mask removes: four for each bit. */
static uint64_t hole_inodes(uint16_t holes) {
    uint64_t gone = 0;
    for (uint32_t bit = 0; bit < 16u; bit++) {
        gone |= ((holes >> bit) & 1u) != 0 ? (uint64_t)0xf << (bit * 4u) : 0u;
    }
    return gone;
}

/* The free mask: holes, inodes with no mode, dead inodes nothing claims. */
static uint64_t free_of(const struct claims *cl, const struct xfs *fs, uint32_t agno,
                        const struct xfs_rp_found_chunk *c, uint64_t hole_bits) {
    uint64_t freemask = hole_bits | (c->valid & ~c->used);
    uint64_t dead = ~hole_bits & ~c->valid;
    for (uint32_t i = 0; i < XFS_INODES_PER_CHUNK; i++) {
        if (((dead >> i) & 1u) && !claimed(cl, chunk_ino(fs, agno, c->startino + i))) {
            freemask |= (uint64_t)1 << i;
        }
    }
    return freemask;
}

/* One record in the inode tree's own format. */
static void put_record(const struct xfs *fs, uint8_t *rec, uint32_t startino, uint16_t holes,
                       uint64_t freemask, uint64_t hole_bits) {
    xfs_inobt_rec_init(fs, rec, startino);
    if (fs->sparse_inodes) {
        xfs_put_be16(rec + 4u, holes);
        rec[6] = (uint8_t)(XFS_INODES_PER_CHUNK - (uint32_t)__builtin_popcountll(hole_bits));
    }
    xfs_inobt_set_freecount(fs, rec, (uint32_t)__builtin_popcountll(freemask & ~hole_bits));
    xfs_put_be64(rec + XFS_INOBT_REC_FREE, freemask);
}

/* Dead inodes no reverse map names: taken as free. Said, because when the
 * group's map is lost this is a file whose blocks cannot be found. */
static void note_unfound(struct xfs_rp *rp, uint32_t agno, const struct xfs_rp_found_chunk *c,
                         uint64_t freemask) {
    uint64_t unfound = freemask & c->present & ~c->valid;
    for (uint32_t i = 0; i < XFS_INODES_PER_CHUNK; i++) {
        if ((unfound >> i) & 1u) {
            rp->r->inodes_unfound++;
            kprintf("xfs: repair: inode %llu is not an inode and no reverse map names it: taken "
                    "as free (it owned no blocks, or they cannot be found)\n",
                    (unsigned long long)chunk_ino(rp->fs, agno, c->startino + i));
        }
    }
}

/* The group's chunks, from what its scan found; an all-free one dropped. */
static int finish_chunks(struct xfs_rp *rp, struct xfs_rp_group *g, const struct pending *p,
                         const struct claims *cl) {
    g->chunks = xfs_rp_carve(rp, (uint64_t)p->n * XFS_INOBT_REC_SIZE + 8u);
    if (g->chunks == NULL) {
        rp->r->arena_needed = rp->o->arena_bytes + (uint64_t)p->n * XFS_INOBT_REC_SIZE + 4096u;
        return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold a group's chunks");
    }
    for (uint32_t c = 0; c < p->n; c++) {
        uint16_t holes = holes_of(rp->fs, p->chunk[c].present);
        uint64_t hole_bits = hole_inodes(holes);
        uint64_t freemask = free_of(cl, rp->fs, g->agno, &p->chunk[c], hole_bits);
        note_unfound(rp, g->agno, &p->chunk[c], freemask);
        if (freemask == ~(uint64_t)0) {
            continue; /* nothing in use: nothing can name its inodes */
        }
        put_record(rp->fs, g->chunks + (uint64_t)g->nchunks++ * XFS_INOBT_REC_SIZE,
                   p->chunk[c].startino, holes, freemask, hole_bits);
    }
    return KERR_OK;
}

static void report_group(const struct xfs_rp_group *g) {
    kprintf("xfs: repair: group %u: %u inode chunks (%s), %u inode reverse-map records (%s)\n",
            g->agno, g->nchunks, g->chunks_exact ? "from its inode tree" : "found by scanning",
            g->nrmap, g->rmap_lost ? "the map is lost" : g->rmap_exact ? "a whole tree" : "leaves");
}

int xfs_rp_evidence(struct xfs_rp *rp) {
    struct pending p[RP_GROUPS_MAX] = {0};
    struct claims cl = {0};
    int rc = KERR_OK;
    for (uint32_t gi = 0; rc == KERR_OK && gi < rp->ngroups; gi++) {
        rc = gather(rp, &rp->groups[gi], &p[gi]);
    }
    rc = rc != KERR_OK ? rc : list_dead(rp, p, &cl);
    rc = rc != KERR_OK ? rc : ask_every_map(rp, &cl);
    for (uint32_t gi = 0; rc == KERR_OK && gi < rp->ngroups; gi++) {
        struct xfs_rp_group *g = &rp->groups[gi];
        rc = g->chunks_exact ? KERR_OK : finish_chunks(rp, g, &p[gi], &cl);
        report_group(g);
    }
    return rc != KERR_OK && rp->r->refused == NULL
               ? xfs_rp_refuse(rp, rc, "a damaged group's evidence could not be read")
               : rc;
}

/* ── the later passes' view of a group ────────────────────────────────── */

int xfs_rp_inobt_each(struct xfs_rp *rp, uint32_t agno,
                      int (*visit)(void *self, const uint8_t *rec), void *self) {
    const struct xfs_rp_group *g = xfs_rp_group_of(rp, agno);
    int rc = KERR_OK;
    if (g == NULL || g->rebuilt) {
        return xfs_inobt_each(rp->fs, agno, visit, self);
    }
    for (uint32_t i = 0; rc == KERR_OK && i < g->nchunks; i++) {
        rc = visit(self, g->chunks + (uint64_t)i * XFS_INOBT_REC_SIZE);
    }
    return rc;
}

int xfs_rp_rmap_each(struct xfs_rp *rp, uint32_t agno, xfs_rmap_visit_fn visit, void *self) {
    const struct xfs_rp_group *g = xfs_rp_group_of(rp, agno);
    int rc = KERR_OK;
    if (g == NULL || g->rebuilt) {
        return xfs_rmap_each(rp->fs, agno, visit, self);
    }
    for (uint32_t i = 0; rc == KERR_OK && i < g->nrmap; i++) {
        rc = visit(self, agno, &g->rmap[i]);
    }
    return rc;
}
