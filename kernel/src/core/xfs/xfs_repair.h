/* xfs_repair.h — what the repair passes share (xfs_repair*.c).
 *
 * The passes, in order, each its own file:
 *   headers   (R2) every group's AGF, AGI, AGFL and secondary superblock
 *   scan      (R3) every chunk the inode b-trees hold, every inode in it
 *   plan      (R3) each bad inode's fate, from its first data block
 *   clear     (R3) a bad inode's blocks given back by owner, the inode freed
 *   salvage   (R4) a cleared directory's blocks read for the names they held
 *   dirs      (R4) every good directory's entries judged, its link count
 *   links     (R4) unnamed inodes into /lost+found, files' link counts
 *   recover   (R3) a bad file's data into /lost+found/<ino>.recovered
 *
 * **One table instead of a tree walk.** Every directory inode is found in
 * the inode table, not by descending from the root, so nothing recurses and
 * nothing needs a depth bound; a subtree cut off by a bad directory is still
 * walked, and its top is what the links pass finds unnamed. */
#ifndef MINIKERN_CORE_XFS_XFS_REPAIR_H
#define MINIKERN_CORE_XFS_XFS_REPAIR_H

#include "core/xfs/xfs_btree.h"
#include "core/xfs/xfs_internal.h"

/* An inode's kind in the table: the low three bits of its state byte. */
#define RP_HOLE    0u /* not an inode: a sparse chunk's hole */
#define RP_FREE    1u /* free in its chunk */
#define RP_FILE    2u /* allocated and sound, not a directory */
#define RP_DIR     3u /* allocated and sound, a directory */
#define RP_BAD     4u /* allocated and failed its checks */
#define RP_CLEARED 5u /* was bad, now free */
#define RP_KIND    0x07u
#define RP_SEEN     0x08u /* some sound directory names it */
#define RP_NLINK1   0x10u /* its link count is one */
#define RP_NLINK0   0x20u /* its link count is zero: unlinked, still open */
#define RP_SALVAGED 0x40u /* a cleared directory's blocks named it */
#define RP_RESET    0x80u /* a free inode that is not one: to be rewritten as free */
#define RP_REFS_MAX 0xffffu

/* What becomes of a bad inode (xfs_repair_plan.c), decided before anything
 * is written: its blocks freed, read as a directory's first and then freed,
 * or kept and given to a new file in /lost+found. */
#define RP_FATE_CLEAR 0u /* it owns no data blocks */
#define RP_FATE_DIR   1u /* its first data block is a directory block of its own */
#define RP_FATE_FILE  2u /* anything else: its data is recovered, never freed */

/* One reverse-map record of a bad inode, kept to free after the walk —
 * or, when `keep`, to be given to the file that recovers it. */
struct xfs_rp_extent {
    uint64_t owner;
    uint64_t offset;
    uint32_t agno;
    uint32_t start;
    uint32_t count;
    bool keep;   /* data of a recovered file: moved, not freed */
    bool shared; /* some block of it is another file's too (reflink) */
};

struct xfs_rp_group;

/* A repair in progress: the table, the lists, and what it has found. */
struct xfs_rp {
    struct xfs *fs;
    const struct xfs_repair_opts *o;
    struct xfs_repair_report *r;
    uint8_t *arena_at;   /* the arena not yet carved */
    uint64_t arena_left;
    uint64_t *chunk;     /* each chunk's first inode, ascending */
    uint32_t nchunks;
    uint32_t chunk_cap;
    uint8_t *state;      /* XFS_INODES_PER_CHUNK per chunk */
    uint16_t *refs;      /* entries naming each inode, saturating */
    uint64_t *bad;       /* the bad inodes' numbers */
    uint8_t *fate;       /* RP_FATE_* of each, in the same order */
    uint32_t nbad;
    uint32_t bad_cap;
    struct xfs_rp_extent *ext;
    uint32_t next;
    uint32_t ext_cap;
    bool dirs_unread;    /* a sound directory could not be listed */
    bool writing;        /* NEEDSREPAIR is set: the first change has been made */
    uint64_t lostfound;  /* 0 until found or made */
    uint32_t names_shown; /* salvaged names printed, bounded so a log keeps the rest */
    struct xfs_rp_group *groups; /* the damaged groups (R5), RP_GROUPS_MAX carved first */
    uint32_t ngroups;
    bool sb_damaged;     /* a secondary superblock or the group count: refused */
    uint32_t shown;      /* damaged blocks printed in full, bounded */
    uint8_t *scanbuf;    /* one device read of a group scan (R5), carved once */
};

/* The global inode number of chunk-relative slot `i` of the table. */
static inline uint64_t xfs_rp_ino(const struct xfs_rp *rp, uint64_t slot) {
    return rp->chunk[slot / XFS_INODES_PER_CHUNK] + slot % XFS_INODES_PER_CHUNK;
}

static inline uint8_t xfs_rp_kind(const struct xfs_rp *rp, uint64_t slot) {
    return rp->state[slot] & RP_KIND;
}

static inline uint64_t xfs_rp_slots(const struct xfs_rp *rp) {
    return (uint64_t)rp->nchunks * XFS_INODES_PER_CHUNK;
}

/* Takes `bytes` from the arena, eight-aligned; NULL when it has not got them. */
void *xfs_rp_carve(struct xfs_rp *rp, uint64_t bytes);

/* Called before a pass's first change: a checkpoint, then `NEEDSREPAIR` on
 * disk, once per repair. KERR_INVAL in check-only mode, which writes nothing. */
int xfs_rp_will_write(struct xfs_rp *rp);

/* Locks inode `ino` exclusive into `h` for one change when the repair is live
 * (`live`); nothing otherwise. Leave with `xfs_held_leave`. */
int xfs_rp_hold(struct xfs_rp *rp, uint64_t ino, struct xfs_held *h);

/* Records why the repair stopped, once: the first reason is the one kept. */
int xfs_rp_refuse(struct xfs_rp *rp, int rc, const char *why);

/* R2: every group's headers and trees against the geometry; counts
 * `header_faults`, records the damaged groups (R5). KERR_NOTSUP for what is
 * not rebuilt: a secondary superblock, the geometry, too many groups. */
/* How far the run is, for whoever watches (xfs_repair_watch): thousandths, and what it is doing. */
void xfs_rp_tell(uint32_t permille, const char *what);

int xfs_rp_headers(struct xfs_rp *rp);

/* R3: the table — every chunk, every inode in it verified. KERR_NOMEM with
 * `arena_needed` when the arena cannot hold it. */
int xfs_rp_scan(struct xfs_rp *rp);

/* The table slot of inode `ino`, or false when no chunk holds it. */
bool xfs_rp_slot_of(const struct xfs_rp *rp, uint64_t ino, uint64_t *slot);

/* R3: every bad inode's reverse-map records collected, salvaged when they
 * held directory entries, given back; the inode freed. */
int xfs_rp_clear(struct xfs_rp *rp);

/* R4: the directory data blocks among the collected records of bad inode
 * `ino`, read for the entries they held. */
void xfs_rp_salvage(struct xfs_rp *rp, uint64_t ino);

/* R4: every sound directory's entries judged and its link count; then the
 * unnamed inodes linked into /lost+found and every file's link count. */
int xfs_rp_dirs(struct xfs_rp *rp);
int xfs_rp_links(struct xfs_rp *rp);

/* Sets an inode's link count to `want`, from what its inode says now. */
int xfs_rp_set_nlink(struct xfs_rp *rp, uint64_t ino, uint32_t have, uint32_t want);

/* Whether a record is of the data fork (not the attribute fork, not a fork
 * b-tree block); unwritten data included. */
static inline bool xfs_rp_is_data(const struct xfs_rp_extent *e) {
    return (e->offset & (XFS_RMAP_OFF_ATTR | XFS_RMAP_OFF_BMBT)) == 0;
}

/* The filesystem block a record starts at. */
static inline uint64_t xfs_rp_fsb(const struct xfs *fs, const struct xfs_rp_extent *e) {
    return ((uint64_t)e->agno << fs->agblklog) | e->start;
}

/* The collected records of inode `ino`: `[*first, *end)` once they are
 * sorted (`xfs_rp_plan` sorts them), data first, in file order. */
void xfs_rp_records_of(const struct xfs_rp *rp, uint64_t ino, uint32_t *first, uint32_t *end);

/* R3: the records sorted, and every bad inode's fate decided and reported
 * — a regular file's data marked to be kept. KERR_NOTSUP (refused, nothing
 * written) when a file's records cannot be one file's map. */
int xfs_rp_plan(struct xfs_rp *rp);

/* The last pass: every bad inode whose fate is a file given to a new file
 * `/lost+found/<ino>.recovered`, its blocks moved to it, then freed. */
int xfs_rp_recover(struct xfs_rp *rp);

/* `/lost+found`, found or made (mode 0700), in `rp->lostfound`. */
int xfs_rp_lost_found(struct xfs_rp *rp);

/* A bad inode made free: both inode trees, the counter, the inode itself. */
int xfs_rp_free_inode(struct xfs_rp *rp, uint64_t ino);

/* ── R5: damaged groups ────────────────────────────────────────────────── */

#define RP_GROUPS_MAX 8u /* damaged groups one repair rebuilds; more is refused */

/* What was found wrong with a group (`xfs_rp_group.faults`). */
#define RP_GF_AGF   0x01u /* the AGF fails its checks */
#define RP_GF_AGI   0x02u /* the AGI */
#define RP_GF_AGFL  0x04u /* the free list */
#define RP_GF_SPACE 0x08u /* a free-space, reverse-map or reference-count tree */
#define RP_GF_INODE 0x10u /* an inode or free-inode tree */

/* A damaged group: what is wrong, and the evidence the rebuild goes on —
 * its inode chunks and the reverse-map records of its blocks, read from its
 * own trees where they still hold together, otherwise found by scanning
 * the group (xfs_repair_evidence.c). */
struct xfs_rp_group {
    uint32_t agno;
    uint32_t faults;
    bool chunks_exact;  /* from the inode tree: allocation exactly as it was */
    bool rmap_exact;    /* from a reverse map that holds together */
    bool rmap_lost;     /* no reverse map: a dead inode's blocks here cannot be found */
    bool keep_unlinked; /* the AGI was sound: its unlinked lists are kept */
    bool rebuilt;
    uint8_t *chunks;    /* inode-tree records, XFS_INOBT_REC_SIZE each, by start */
    uint32_t nchunks;
    struct xfs_rmap_rec *rmap; /* by start */
    uint32_t nrmap;
    uint32_t unlinked[XFS_AGI_UNLINKED_BUCKETS];
};

/* The six trees a group can have. */
enum xfs_rp_tree { RP_TREE_BNO, RP_TREE_CNT, RP_TREE_RMAP, RP_TREE_REFC, RP_TREE_INO,
                   RP_TREE_FINO, RP_TREES };

const char *xfs_rp_tree_name(enum xfs_rp_tree t);
bool xfs_rp_tree_present(const struct xfs *fs, enum xfs_rp_tree t);

/* A cursor for tree `t` of group `agno` — filesystem, ops, magic — with no
 * root yet; `xfs_rp_tree_open` also reads the root from the header. */
void xfs_rp_tree_cursor(struct xfs *fs, enum xfs_rp_tree t, uint32_t agno,
                        struct xfs_btree_cur *cur);
int xfs_rp_tree_open(struct xfs *fs, enum xfs_rp_tree t, uint32_t agno, struct xfs_btree_cur *cur);

/* Walks the whole tree, counting its records: whether it holds together. */
int xfs_rp_tree_walk(struct xfs *fs, enum xfs_rp_tree t, uint32_t agno, uint64_t *records);

/* What the bytes of a damaged block look like (all zeroes, another XFS
 * structure by name, text, other data), and the same printed with the
 * first 64 of them in hex, as "<what> <where> holds …". */
const char *xfs_rp_classify(const uint8_t *at, uint32_t len);
void xfs_rp_show(const char *what, unsigned long long where, const uint8_t *at, uint32_t len);

/* Group `agno`'s length in blocks: the last one is whatever is left. */
uint32_t xfs_rp_group_length(const struct xfs *fs, uint32_t agno);

/* The damaged group `agno`, or NULL when it is sound. */
struct xfs_rp_group *xfs_rp_group_of(struct xfs_rp *rp, uint32_t agno);

/* Whether group `agno`'s trees can be walked: sound, or rebuilt. */
bool xfs_rp_group_trusted(struct xfs_rp *rp, uint32_t agno);

/* R5: each damaged group's evidence gathered (trees where they hold,
 * scanning otherwise), and the scan's and clear pass's view of it. */
int xfs_rp_evidence(struct xfs_rp *rp);
int xfs_rp_inobt_each(struct xfs_rp *rp, uint32_t agno,
                      int (*visit)(void *self, const uint8_t *rec), void *self);
int xfs_rp_rmap_each(struct xfs_rp *rp, uint32_t agno, xfs_rmap_visit_fn visit, void *self);

/* R5: every damaged group rebuilt from what owns its blocks — planned for
 * all of them first, so a refusal comes before anything is written; in
 * check-only mode only planned and reported. */
int xfs_rp_rebuild(struct xfs_rp *rp);

/* Sorts `n` elements of `size` bytes in place (heap sort: no recursion,
 * no allocation), `before` the strict order. */
void xfs_rp_sort(void *base, uint32_t n, uint32_t size,
                 bool (*before)(const void *a, const void *b));


/* One inode chunk a group scan found: which of its inodes sit in an inode
 * block (`present`), which of those are themselves (`valid`), and which of
 * those have a mode (`used`). Bit i is inode `startino + i`. */
struct xfs_rp_found_chunk {
    uint32_t startino;
    uint64_t present;
    uint64_t valid;
    uint64_t used;
};

/* What a group scan is asked for and what it found. */
struct xfs_rp_scan_out {
    bool want_chunks;
    bool want_rmap;
    bool overflow;      /* a list filled: the arena is too small */
    struct xfs_rp_found_chunk *chunk;
    uint32_t nchunks, chunk_cap;
    struct xfs_rmap_rec *leaf; /* inode-owned records of every reverse-map leaf found */
    uint32_t nleaf, leaf_cap;
    uint32_t root[16];         /* reverse-map nodes: candidate roots */
    uint8_t root_level[16];
    uint32_t nroots;
    uint64_t rmap_blocks;      /* reverse-map blocks of this group found */
    uint32_t len;              /* the group's blocks: records past it are not believed */
};

/* Reads group `agno` (`len` blocks) end to end for inode blocks and
 * reverse-map blocks, as `o` asks (xfs_repair_groupscan.c). */
int xfs_rp_scan_group(struct xfs_rp *rp, uint32_t agno, uint32_t len, struct xfs_rp_scan_out *o);


/* ── R5: a group's rebuild (xfs_repair_owners.c, xfs_repair_rebuild.c) ─── */

/* What an owner record of a rebuilt group stands for. */
#define RP_OWN_META 0u /* a structure, a fork b-tree block, an attribute block: never shared */
#define RP_OWN_DATA 1u /* a sound inode's data: shared only on a reflink filesystem */
#define RP_OWN_EVID 2u /* a bad inode's, from the evidence: kept for R3 to recover */
#define RP_OWN_GONE 3u /* evidence that conflicts with what a sound inode says: dropped */

struct xfs_rp_owner {
    struct xfs_rmap_rec r;
    uint32_t kind;
};

/* One group's rebuild: its owners, and a bump allocator over the scratch
 * the rebuild works in (the bad-extent list's room, unused until the clear
 * pass — R3 fills it only after every group is rebuilt). */
struct xfs_rp_build {
    struct xfs_rp_group *g;
    uint32_t len;
    struct xfs_rp_owner *own; /* in key order once `xfs_rp_owners` returns */
    uint32_t nown;
    uint8_t *scratch;
    uint64_t used, room;
    uint32_t dropped;         /* evidence records dropped */
};

/* Room for `bytes` more in the build's scratch; NULL (and the repair
 * refused for want of arena) when there is none. */
void *xfs_rp_build_take(struct xfs_rp *rp, struct xfs_rp_build *b, uint64_t bytes);

/* Every record of what owns group `b->g`'s blocks: its headers, log and
 * inode chunks, every sound inode's forks there, and the bad inodes'
 * evidence that does not conflict — merged by the checker's rule and in
 * the reverse map's key order. KERR_NOTSUP when sound owners overlap
 * where nothing may (refused, nothing written). */
int xfs_rp_owners(struct xfs_rp *rp, struct xfs_rp_build *b);

#endif
