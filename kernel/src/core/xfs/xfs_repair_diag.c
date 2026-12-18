/* Repair diagnostics: what a damaged block holds instead of what it should.
 *
 * **What overwrote it is evidence.** A header or inode that fails its checks
 * was written over by something, and the something says what went wrong: all
 * zeroes is a block never written (or discarded), all ones an erased flash
 * page, another XFS structure a write that went to the wrong place (or a
 * stale copy), and anything else — file data — a data write that landed on
 * metadata. So every damaged block a repair meets is printed: which check it
 * failed, its first 64 bytes, and what they look like. Pure: nothing here
 * reads the disk. */
#include "core/console.h"
#include "core/xfs/xfs_repair.h"

#include <stddef.h>

#define SHOW_BYTES 64u

/* A structure known by the big-endian word at the start of its block. */
struct known_magic {
    uint32_t magic;
    const char *name;
};

static const struct known_magic magic32[] = {
    {XFS_SB_MAGIC, "an XFS superblock"},
    {XFS_AGF_MAGIC, "an AGF"},
    {XFS_AGI_MAGIC, "an AGI"},
    {XFS_AGFL_MAGIC, "an AGFL"},
    {XFS_BNOBT_MAGIC, "a by-block free-space tree block"},
    {XFS_CNTBT_MAGIC, "a by-size free-space tree block"},
    {XFS_INOBT_MAGIC, "an inode tree block"},
    {XFS_FINOBT_MAGIC, "a free-inode tree block"},
    {XFS_RMAP_MAGIC, "a reverse-map tree block"},
    {XFS_REFC_MAGIC, "a reference-count tree block"},
    {XFS_BMBT_CRC_MAGIC, "a file's extent tree block"},
    {XFS_DIR3_BLOCK_MAGIC, "a directory block"},
    {XFS_DIR3_DATA_MAGIC, "a directory data block"},
    {XFS_DIR3_FREE_MAGIC, "a directory free-index block"},
    {XFS_ATTR3_RMT_MAGIC, "a remote attribute value block"},
    {XFS_SYMLINK_MAGIC, "a remote symlink block"},
    {0xfeedbabeu, "a log record header"},
    {0x53514c69u, "an SQLite database header (\"SQLi…\")"},
};

/* Structures known by the 16-bit magic of their da-tree header, at byte 8. */
static const struct known_magic magic16_at8[] = {
    {XFS_DIR3_LEAF1_MAGIC, "a directory leaf block"},
    {XFS_DIR3_LEAFN_MAGIC, "a directory leaf block (node form)"},
    {XFS_DA3_NODE_MAGIC, "a directory or attribute node block"},
    {0x3beeu, "an attribute leaf block"},
};

static bool all_bytes(const uint8_t *at, uint32_t len, uint8_t v) {
    for (uint32_t i = 0; i < len; i++) {
        if (at[i] != v) {
            return false;
        }
    }
    return true;
}

/* Printable ASCII and whitespace only: a text file's bytes. */
static bool all_text(const uint8_t *at, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) {
        if ((at[i] < 0x20u || at[i] > 0x7eu) && at[i] != '\n' && at[i] != '\t' && at[i] != '\r') {
            return false;
        }
    }
    return true;
}

static const char *lookup(const struct known_magic *t, uint32_t n, uint32_t magic) {
    for (uint32_t i = 0; i < n; i++) {
        if (t[i].magic == magic) {
            return t[i].name;
        }
    }
    return NULL;
}

const char *xfs_rp_classify(const uint8_t *at, uint32_t len) {
    const char *name;
    if (len >= 4u && (name = lookup(magic32, sizeof magic32 / sizeof magic32[0],
                                    xfs_be32(at))) != NULL) {
        return name;
    }
    if (len >= 2u && xfs_be16(at) == XFS_DINODE_MAGIC) {
        return "an inode";
    }
    if (len >= 10u && (name = lookup(magic16_at8, sizeof magic16_at8 / sizeof magic16_at8[0],
                                     xfs_be16(at + 8u))) != NULL) {
        return name;
    }
    if (all_bytes(at, len, 0)) {
        return "all zeroes (never written, or discarded)";
    }
    if (all_bytes(at, len, 0xffu)) {
        return "all ones (erased)";
    }
    return all_text(at, len) ? "text" : "other data (a file's, most likely)";
}

void xfs_rp_show(const char *what, unsigned long long where, const uint8_t *at, uint32_t len) {
    uint32_t n = len < SHOW_BYTES ? len : SHOW_BYTES;
    kprintf("xfs: repair: %s %llu holds %s; its first %u bytes:\n", what, where,
            xfs_rp_classify(at, n), n);
    for (uint32_t row = 0; row < n; row += 16u) {
        kprintf("xfs: repair:   %02x:", row);
        for (uint32_t i = row; i < row + 16u && i < n; i++) {
            kprintf(" %02x", at[i]);
        }
        kprintf("\n");
    }
}
