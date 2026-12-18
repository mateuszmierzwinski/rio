/* Repair, R2: every group's headers and trees against the geometry.
 *
 * Every later pass walks trees the AGF and AGI root, so a group whose header
 * does not hold together — or whose trees do not — cannot be believed and is
 * marked damaged, to be rebuilt from what owns its blocks (R5,
 * xfs_repair_rebuild.c). Each header is judged by what the primary
 * superblock says the group must be — its number, its length, roots and
 * heights inside it, counts it could hold, a free list inside its ring — and
 * by its own magic, checksum and UUID, **each named on its own**: which of
 * them failed, and what the sector holds instead, is the evidence of what
 * overwrote it (xfs_repair_diag.c). Every group is judged, past a damaged
 * one, so a check-only run reports everything in one pass. A secondary
 * superblock is not rebuilt: one that fails stops the repair. Nothing here
 * writes. */
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs_repair.h"

#define RP_FAULTS_MAX 64u /* faults reported before the pass stops looking */
#define RP_SHOWN_MAX  16u /* damaged sectors printed in full */

/* The group's length: the last one is whatever the filesystem has left. */
uint32_t xfs_rp_group_length(const struct xfs *fs, uint32_t agno) {
    uint64_t start = (uint64_t)agno * fs->agblocks;
    uint64_t left = fs->dblocks > start ? fs->dblocks - start : 0;
    return left < fs->agblocks ? (uint32_t)left : fs->agblocks;
}

/* A tree root and height that could belong to a group of `len` blocks. */
static bool root_ok(const uint8_t *hdr, uint32_t root_off, uint32_t level_off, uint32_t len) {
    uint32_t root = xfs_be32(hdr + root_off), level = xfs_be32(hdr + level_off);
    return root != 0 && root < len && level >= 1u && level <= XFS_BTREE_MAXLEVELS;
}

/* The ring of the free list: how many slots it has. */
static uint32_t agfl_slots(const struct xfs *fs) {
    return (fs->sectsize - XFS_AGFL_BNO) / 4u;
}

/* The names of a header's three self-describing checks. */
struct stamp_names {
    const char *magic, *crc, *uuid;
};

static const struct stamp_names agf_names = {"AGF magic", "AGF checksum", "AGF UUID"};
static const struct stamp_names agi_names = {"AGI magic", "AGI checksum", "AGI UUID"};
static const struct stamp_names agfl_names = {"AGFL magic", "AGFL checksum", "AGFL UUID"};

/* Which of the trio every v5 header carries fails, or NULL. */
static const char *stamp_fault(struct xfs *fs, const uint8_t *at, uint32_t magic, uint32_t crc_off,
                               uint32_t uuid_off, const struct stamp_names *n) {
    if (xfs_be32(at) != magic) {
        return n->magic;
    }
    if (!xfs_crc_ok(fs, at, fs->sectsize, crc_off)) {
        return n->crc;
    }
    return xfs_uuid_ok(fs, at + uuid_off) ? NULL : n->uuid;
}

/* The AGF's four tree roots, each judged by name. */
static const char *agf_roots_fault(const struct xfs *fs, const uint8_t *agf, uint32_t len) {
    if (!root_ok(agf, XFS_AGF_ROOTS, XFS_AGF_LEVELS, len)) {
        return "AGF by-block tree root or height";
    }
    if (!root_ok(agf, XFS_AGF_ROOTS + 4u, XFS_AGF_LEVELS + 4u, len)) {
        return "AGF by-size tree root or height";
    }
    if (fs->has_rmapbt && !root_ok(agf, XFS_AGF_ROOTS + 8u, XFS_AGF_LEVELS + 8u, len)) {
        return "AGF reverse-map tree root or height";
    }
    return fs->has_reflink && !root_ok(agf, XFS_AGF_REFC_ROOT, XFS_AGF_REFC_LEVEL, len)
               ? "AGF reference-count tree root or height"
               : NULL;
}

static const char *agf_fault(struct xfs *fs, uint32_t agno, const uint8_t *agf) {
    uint32_t len = xfs_rp_group_length(fs, agno), ring = agfl_slots(fs);
    const char *f = stamp_fault(fs, agf, XFS_AGF_MAGIC, XFS_AGF_CRC, XFS_AGF_UUID, &agf_names);
    if (f != NULL) {
        return f;
    }
    if (xfs_be32(agf + XFS_AGF_SEQNO) != agno) {
        return "AGF group number";
    }
    if (xfs_be32(agf + XFS_AGF_LENGTH) != len) {
        return "AGF length";
    }
    if ((f = agf_roots_fault(fs, agf, len)) != NULL) {
        return f;
    }
    if (xfs_be32(agf + XFS_AGF_FLFIRST) >= ring || xfs_be32(agf + XFS_AGF_FLLAST) >= ring ||
        xfs_be32(agf + XFS_AGF_FLCOUNT) > ring) {
        return "AGF free list position";
    }
    return xfs_be32(agf + XFS_AGF_FREEBLKS) > len || xfs_be32(agf + XFS_AGF_LONGEST) > len
               ? "AGF free-space counts"
               : NULL;
}

/* Whether every unlinked list's head is null or an inode the group has. */
static bool unlinked_ok(const struct xfs *fs, const uint8_t *agi, uint32_t len) {
    uint64_t inodes = (uint64_t)len << fs->inopblog;
    for (uint32_t i = 0; i < XFS_AGI_UNLINKED_BUCKETS; i++) {
        uint32_t head = xfs_be32(agi + XFS_AGI_UNLINKED + i * 4u);
        if (head != XFS_NULL_AGINO && head >= inodes) {
            return false;
        }
    }
    return true;
}

static const char *agi_fault(struct xfs *fs, uint32_t agno, const uint8_t *agi) {
    uint32_t len = xfs_rp_group_length(fs, agno);
    uint32_t count = xfs_be32(agi + XFS_AGI_COUNT);
    const char *f = stamp_fault(fs, agi, XFS_AGI_MAGIC, XFS_AGI_CRC, XFS_AGI_UUID, &agi_names);
    if (f != NULL) {
        return f;
    }
    if (xfs_be32(agi + XFS_AGI_SEQNO) != agno) {
        return "AGI group number";
    }
    if (xfs_be32(agi + XFS_AGI_LENGTH) != len) {
        return "AGI length";
    }
    if (!root_ok(agi, XFS_AGI_ROOT, XFS_AGI_LEVEL, len)) {
        return "AGI inode tree root or height";
    }
    if (fs->has_finobt && !root_ok(agi, XFS_AGI_FREE_ROOT, XFS_AGI_FREE_LEVEL, len)) {
        return "AGI free-inode tree root or height";
    }
    if ((uint64_t)count > ((uint64_t)len << fs->inopblog) ||
        xfs_be32(agi + XFS_AGI_FREECOUNT) > count) {
        return "AGI inode counts";
    }
    return unlinked_ok(fs, agi, len) ? NULL : "AGI unlinked list head";
}

/* The free list's own header, and every block the AGF says is on it. */
static const char *agfl_fault(struct xfs *fs, uint32_t agno, const uint8_t *agf,
                              const uint8_t *agfl) {
    uint32_t ring = agfl_slots(fs), len = xfs_rp_group_length(fs, agno);
    uint32_t at = xfs_be32(agf + XFS_AGF_FLFIRST), n = xfs_be32(agf + XFS_AGF_FLCOUNT);
    const char *f = stamp_fault(fs, agfl, XFS_AGFL_MAGIC, XFS_AGFL_CRC, XFS_AGFL_UUID,
                                &agfl_names);
    if (f != NULL) {
        return f;
    }
    if (xfs_be32(agfl + XFS_AGFL_SEQNO) != agno) {
        return "AGFL group number";
    }
    for (uint32_t i = 0; i < n; i++, at = (at + 1u) % ring) {
        uint32_t bno = xfs_be32(agfl + XFS_AGFL_BNO + at * 4u);
        if (bno == 0 || bno >= len) {
            return "AGFL block outside the group";
        }
    }
    return NULL;
}

/* A secondary superblock: a copy of the primary's geometry. */
static const char *sb_fault(struct xfs *fs, const uint8_t *sb) {
    if (xfs_be32(sb) != XFS_SB_MAGIC) {
        return "secondary superblock magic";
    }
    if (!xfs_crc_ok(fs, sb, fs->sectsize, XFS_SB_CRC)) {
        return "secondary superblock checksum";
    }
    return xfs_be32(sb + XFS_SB_BLOCKSIZE) != fs->blocksize ||
                   xfs_be32(sb + XFS_SB_AGBLOCKS) != fs->agblocks ||
                   xfs_be32(sb + XFS_SB_AGCOUNT) != fs->agcount
               ? "secondary superblock geometry"
               : NULL;
}

static const char *sector_fault(struct xfs *fs, uint32_t agno, uint32_t sector, const uint8_t *at,
                                const uint8_t *agf) {
    switch (sector) {
    case XFS_AGF_SECTOR: return agf_fault(fs, agno, at);
    case XFS_AGI_SECTOR: return agi_fault(fs, agno, at);
    case XFS_AGFL_SECTOR: return agfl_fault(fs, agno, agf, at);
    default: return agno == 0 ? NULL : sb_fault(fs, at);
    }
}

/* Counts and prints one fault; and, the first few times, what the damaged
 * sector holds (`at`, NULL when nothing could be read). */
static void fault(struct xfs_rp *rp, uint32_t agno, const char *what, const uint8_t *at) {
    if (what == NULL) {
        return;
    }
    rp->r->header_faults++;
    kprintf("xfs: repair: group %u: %s\n", agno, what);
    if (at != NULL && rp->shown < RP_SHOWN_MAX) {
        rp->shown++;
        xfs_rp_show("the damaged header sector of group", agno, at, rp->fs->sectsize);
    }
}

/* Judges one header sector of group `agno` — sector 0 is the superblock (a
 * secondary one past group 0) — and reports a fault. The free list is
 * judged against `agf`, the group's sound AGF. Whether it was sound. */
static bool judge_sector(struct xfs_rp *rp, uint32_t agno, uint32_t sector, const uint8_t *agf) {
    struct bbuf *b;
    uint8_t *at;
    const char *what;
    if (xfs_group_header(rp->fs, agno, sector, &b, &at) != KERR_OK) {
        fault(rp, agno, "a header block could not be read", NULL);
        return false;
    }
    what = sector_fault(rp->fs, agno, sector, at, agf);
    fault(rp, agno, what, at);
    bcache_put(rp->fs->cache, b);
    return what == NULL;
}

/* Walks trees `first`..`last` of a group whose header is sound. */
static bool trees_hold(struct xfs_rp *rp, uint32_t agno, enum xfs_rp_tree first,
                       enum xfs_rp_tree last) {
    bool ok = true;
    for (uint32_t t = first; t <= last; t++) {
        uint64_t n;
        int rc = xfs_rp_tree_present(rp->fs, (enum xfs_rp_tree)t)
                     ? xfs_rp_tree_walk(rp->fs, (enum xfs_rp_tree)t, agno, &n)
                     : KERR_OK;
        if (rc != KERR_OK) {
            rp->r->header_faults++;
            kprintf("xfs: repair: group %u: the %s does not hold together (rc %d)\n", agno,
                    xfs_rp_tree_name((enum xfs_rp_tree)t), rc);
            ok = false;
        }
    }
    return ok;
}

/* The free list, behind a sound AGF whose fields say which slots to read. */
static bool agfl_sound(struct xfs_rp *rp, uint32_t agno) {
    struct bbuf *fb;
    uint8_t *agf;
    bool ok;
    if (xfs_group_header(rp->fs, agno, XFS_AGF_SECTOR, &fb, &agf) != KERR_OK) {
        return false;
    }
    ok = judge_sector(rp, agno, XFS_AGFL_SECTOR, agf);
    bcache_put(rp->fs->cache, fb);
    return ok;
}

/* Everything of one group: its four header sectors and its trees; what is
 * wrong, as `RP_GF_*`. */
static uint32_t judge_group(struct xfs_rp *rp, uint32_t agno) {
    uint32_t faults = 0;
    rp->sb_damaged |= !judge_sector(rp, agno, 0, NULL);
    if (!judge_sector(rp, agno, XFS_AGF_SECTOR, NULL)) {
        faults |= RP_GF_AGF | RP_GF_AGFL;
    } else {
        faults |= agfl_sound(rp, agno) ? 0u : RP_GF_AGFL;
        faults |= trees_hold(rp, agno, RP_TREE_BNO, RP_TREE_REFC) ? 0u : RP_GF_SPACE;
    }
    if (!judge_sector(rp, agno, XFS_AGI_SECTOR, NULL)) {
        faults |= RP_GF_AGI;
    } else {
        faults |= trees_hold(rp, agno, RP_TREE_INO, RP_TREE_FINO) ? 0u : RP_GF_INODE;
    }
    return faults;
}

/* Records a damaged group; false when there are more than one repair takes. */
static bool note_group(struct xfs_rp *rp, uint32_t agno, uint32_t faults) {
    if (rp->ngroups >= RP_GROUPS_MAX) {
        return false;
    }
    rp->groups[rp->ngroups++] = (struct xfs_rp_group){.agno = agno, .faults = faults};
    rp->r->groups_damaged++;
    return true;
}

/* The damaged-group list, carved first. */
static int carve_groups(struct xfs_rp *rp) {
    rp->groups = xfs_rp_carve(rp, RP_GROUPS_MAX * sizeof(struct xfs_rp_group));
    if (rp->groups != NULL) {
        return KERR_OK;
    }
    rp->r->arena_needed = RP_GROUPS_MAX * sizeof(struct xfs_rp_group) + 4096u;
    return xfs_rp_refuse(rp, KERR_NOMEM, "the arena cannot hold the group list");
}

/* **Looks past a damaged group, but not for ever**: a damaged superblock
 * can claim four billion groups (the mount checks only that they cover the
 * filesystem), so the group count must match the size, and the pass stops
 * after `RP_FAULTS_MAX` faults or one damaged group too many. **Every group
 * damaged is refused too**: that is the wrong device or a wrong offset, and
 * a rebuild would write a filesystem over whatever it really holds. */
int xfs_rp_headers(struct xfs_rp *rp) {
    const struct xfs *fs = rp->fs;
    uint64_t groups = (fs->dblocks + fs->agblocks - 1u) / fs->agblocks;
    if (carve_groups(rp) != KERR_OK) {
        return KERR_NOMEM;
    }
    if (groups != fs->agcount) {
        fault(rp, 0, "the superblock's group count does not match its size", NULL);
        return xfs_rp_refuse(rp, KERR_NOTSUP, "the superblock's geometry is damaged");
    }
    for (uint32_t agno = 0; agno < fs->agcount && rp->r->header_faults < RP_FAULTS_MAX; agno++) {
        uint32_t faults = judge_group(rp, agno);
        if (faults != 0 && !note_group(rp, agno, faults)) {
            return xfs_rp_refuse(rp, KERR_NOTSUP, "more groups are damaged than one repair rebuilds");
        }
    }
    if (rp->r->header_faults >= RP_FAULTS_MAX) {
        return xfs_rp_refuse(rp, KERR_NOTSUP, "too many damaged headers to be damage");
    }
    if (rp->ngroups == fs->agcount) {
        return xfs_rp_refuse(rp, KERR_NOTSUP, "every group is damaged: a misreading (the wrong "
                                              "device or offset), not damage");
    }
    return rp->sb_damaged
               ? xfs_rp_refuse(rp, KERR_NOTSUP, "a secondary superblock is damaged (not rebuilt)")
               : KERR_OK;
}

struct xfs_rp_group *xfs_rp_group_of(struct xfs_rp *rp, uint32_t agno) {
    for (uint32_t i = 0; i < rp->ngroups; i++) {
        if (rp->groups[i].agno == agno) {
            return &rp->groups[i];
        }
    }
    return NULL;
}

bool xfs_rp_group_trusted(struct xfs_rp *rp, uint32_t agno) {
    const struct xfs_rp_group *g = xfs_rp_group_of(rp, agno);
    return g == NULL || g->rebuilt;
}
