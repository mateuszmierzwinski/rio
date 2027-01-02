/* xfs — a reader for XFS v5, over a buffer cache over a block device.
 *
 * Why XFS at all, for a kernel this small: **Linux can check our work.**
 * `mkfs.xfs` makes the images, `xfs_repair -n` says whether what we wrote
 * is still a valid filesystem, and `xfs_db` prints any structure we doubt.
 * No format we invented could be held to that standard.
 *
 * What is supported, deliberately narrowly:
 *
 *   - **v5 only** (CRC metadata), and the feature flags in
 *     XFS_FEAT_*_SUPPORTED. Anything else is **refused at mount**, which is
 *     the whole of this reader's safety argument: a filesystem it does not
 *     fully understand is one it must not touch, because misreading a btree
 *     is how a reader becomes a corrupter.
 *   - Inodes in the classic layout: 256- or 512-byte inodes, 32-bit extent
 *     counts. An inode with XFS_DIFLAG2_NREXT64 **is read**: the flag moves
 *     two fields rather than widening them, and `xfs_inode.c` reads them
 *     from where the flag puts them. (This line said "is refused" long
 *     after that stopped being true.)
 *   - Data in **extents** (XFS_DINODE_FMT_EXTENTS) or inside the inode
 *     (LOCAL). A fork in **btree** format is refused: that is a file with
 *     more extents than fit in an inode, which this cannot yet walk.
 *   - Directories in all three forms — shortform, one block, many blocks —
 *     by walking their data blocks. The hash structures above 32 GiB of
 *     logical offset are never read, so a lookup is a linear scan: right
 *     for a board reading a few hundred entries, wrong for a million.
 *   - **Writing file data, into blocks the file already has.** XFS does not
 *     journal file data, so overwriting an allocated extent changes no
 *     metadata and needs no transaction — which is why it is possible here
 *     at all. Anything that *would* change metadata is refused: a hole, an
 *     extent that was never written, growing a file, creating one. Those
 *     need the log, which is P9.4.
 *   - **Writing file data, into blocks the file already has.** XFS does not
 *     journal file data, so overwriting an allocated extent changes no
 *     metadata and needs no transaction — which is why it is possible here
 *     at all. Anything that *would* change metadata is refused: a hole, an
 *     extent that was never written, growing a file, creating one. Those
 *     need the log, which is P9.4.
 *   - **A dirty log is refused.** Replaying one is not implemented, and
 *     reading a filesystem whose metadata is older than its log is reading
 *     something that is not there. Linux's xfs_repair is what fixes a
 *     crashed filesystem until P9.4 implements recovery.
 *
 * Every structure read is verified: the CRC32C it carries, the UUID that
 * ties it to this filesystem, and the self-identifying field (an inode
 * knows its own number, a directory block knows its owner). A block that
 * fails is KERR_IO, never data.
 *
 * Nothing here is derived from Linux source. The on-disk format is an ABI
 * (xfs_format.h), measured from real images.
 */
#ifndef MINIKERN_CORE_XFS_XFS_H
#define MINIKERN_CORE_XFS_XFS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/bcache.h"
#include "core/blockdev.h"
#include "core/rwlock.h"

struct xfs_scratch;

/* The largest inode this reader accepts, and so the largest inline fork it
 * ever copies. 512 is what mkfs.xfs makes by default.
 *
 * **The subtraction is the v4 core, not the v5 one.** A v5 inode core is
 * 176 bytes and a v4 core is 100, so the *same* 512-byte inode presents a
 * 412-byte literal area on v4 against 336 on v5 — the older format leaves
 * more room, not less. This was `- 176u`, so every 512-byte v4 inode was
 * refused with "has a 412-byte fork; this reader caches 336", which is a
 * reader built for one format telling the truth about the wrong one.
 *
 * **Why 512 and not 2048, measured rather than asserted.** This was raised
 * to 1024 to find out, and the answer is arithmetic: a 1024-byte inode's
 * literal area is 924 bytes, the rest of this structure is about 66 more,
 * and a function's prologue takes the total past **1040** — against the
 * 1 KiB frame limit every function in this tree is held to. A frame holding
 * such an inode cannot hold anything else at all, not even its own
 * parameters.
 *
 * So the ceiling is a consequence of that limit rather than an oversight,
 * and the two ways past it are both worse than the limitation. Raising the
 * frame limit gives up the thing that stops a kernel stack being overrun
 * silently. Allocating inodes on the heap would work, and `src/core` uses
 * **no dynamic allocation at all** — that is the hexagon's shape, which is
 * why it carried over from the ARM project untouched, and spending it to
 * read an inode size `mkfs.xfs` does not produce by default is a bad
 * trade.
 *
 * What the experiment did leave behind is worth more than the ceiling: the
 * realtime bitmap inode and the quota inode were each being read from disk
 * onto a fresh stack frame by every function that wanted them — four times
 * and three times respectively, for the same inode — and both now live in
 * `struct xfs`. */
#define XFS_INODE_MAX  512u
#define XFS_FORK_MAX   (XFS_INODE_MAX - 100u)

/* The largest literal area of any inode the format has: 2048 bytes less a
 * v4 core's 100. A fork larger than `XFS_FORK_MAX` is not cached in the
 * inode; it is read from the inode's own block when it is needed
 * (`xfs_inode_fork`). */
#define XFS_LITERAL_MAX (2048u - 100u)

/* The largest directory block this reader will mount.
 *
 * A directory block is `1 << sb_dirblklog` filesystem blocks, and the format
 * allows it up to 64 KiB — `mkfs.xfs -n size=` picks it, and a filesystem
 * built for large directories uses more than one block. Entries do not
 * straddle a directory block, but they **do** straddle the filesystem blocks
 * inside one, and the checksum covers the whole thing, so reading such a
 * directory means having all of it contiguous. Hence a buffer, sized for the
 * largest the format permits rather than for the largest seen so far. */
#define XFS_DIRBLK_MAX 65536u

/* The deepest path this will walk, and the longest name it will match. */
#define XFS_PATH_DEPTH 16u
#define XFS_NAME_MAX   255u

/* One mounted filesystem: its geometry, taken from the superblock. */
/* The label, terminated. Twelve bytes on disk plus the NUL this adds; the
 * on-disk offset is `XFS_SB_FNAME`, which belongs to the format header
 * rather than here. */
#define XFS_LABEL_BYTES 13u

/* The largest attribute fork this reads: any inode's whole literal area.
 * Every buffer of this size is static, so its size costs no stack. */
#define XFS_AFORK_MAX XFS_LITERAL_MAX

/* One inode, parsed, with its inline fork copied out so no cached block
 * stays pinned while a caller walks it. */
struct xfs_inode {
    uint64_t ino;
    uint64_t size;
    uint64_t nblocks;
    uint32_t mode;
    /* **Who owns it**, which this reader did not parse at all until there
     * was something to check it against. The permission bits in `mode` are
     * meaningless without them: "the owner may write" needs to know who the
     * owner is. */
    uint32_t uid;
    uint32_t gid;
    uint32_t nlink;
    uint32_t nextents;
    /* This inode's extent counts are 64-bit and sit at different offsets.
     * **Per inode, not per filesystem**: the superblock feature permits the
     * layout and each inode's `di_flags2` says whether it uses it, so an
     * inode written before the feature was enabled still reads correctly. */
    bool big_extent_counts;
    uint8_t format;
    uint8_t fork[XFS_FORK_MAX];
    /* Cached in `fork`; a fork past it (inodes over 512 bytes) is read from
     * the inode's block on demand (`xfs_inode_fork`). Its real size follows
     * from the inode size and `forkoff` — not stored, because four more
     * bytes here push frames holding two inodes past the 1 KiB limit. */
    uint32_t fork_len;
    /* **The attribute fork**, which shares the literal area with the data
     * fork and begins where `di_forkoff` says.
     *
     * `forkoff` is in eight-byte units and **zero means there is no
     * attribute fork at all** — not "it starts at the beginning", which is
     * the reading that would make every inode appear to have one. Setting
     * the first attribute on an inode therefore has to choose a `forkoff`,
     * and choose it so that the data fork still fits below it.
     *
     * Only the two bytes that *locate* the fork are kept here; its contents
     * are read on demand. Copying them into every inode doubled this struct
     * and pushed three functions holding two inodes over the kernel's 1 KiB
     * frame limit — and most inodes have no attributes at all, so it was
     * paying for the rare case in every one of them. */
    uint8_t aformat;
    uint8_t forkoff;
    /* `XFS_DIFLAG2_REFLINK`: some of this file's blocks may be another
     * file's too. Rewriting or freeing one would change the other file, so
     * the writer refuses to touch such a file's blocks. */
    bool shares_blocks;
    /* This file's data is on the realtime device (`XFS_DIFLAG_REALTIME`).
     * Its extent records are indistinguishable from any other file's, so
     * this flag is the only thing that says where they point. */
    bool realtime;
    /* How many records an extent-format attribute fork holds: the count,
     * not a zero record, is what ends the list. Last, where the four bytes
     * fit in what the flags above leave: placed beside `forkoff` it padded
     * the struct by eight, and four frames that hold an inode went past the
     * kernel's 1 KiB limit. */
    uint32_t naextents;
};

/* The hash pairs of a block directory under conversion: one pair per entry,
 * and an entry is at least sixteen bytes, so a third of the block is past
 * the ceiling. */
#define XFS_DIRPAIRS_BYTES (XFS_DIRBLK_MAX / 3u)

/* Where the filesystem gets the time, when it needs a *wall-clock* one.
 *
 * **A port, because the hexagon cannot know where time comes from.** Every
 * write operation here already takes a `now_s` for timestamps, and that is
 * right for a timestamp — it is an argument of the operation. A quota's
 * grace period is different: it is checked deep inside a charge that three
 * callers reach by different routes, and threading a parameter through all
 * of them to be used in one place is how a signature grows for the
 * convenience of its callee.
 *
 * `is_real` is the part that matters. This board has no real-time clock, so
 * the kernel can offer seconds-since-boot or seconds-since-the-epoch and
 * only the second kind may be compared against a deadline written to disk.
 * A filesystem with no clock installed, or an unreal one, **counts soft
 * limits and does not enforce them** — which is what it did before, and is
 * the honest behaviour rather than a deadline computed from the wrong
 * origin. */
struct xfs_clock {
    uint64_t (*seconds)(void *self);
    bool (*is_real)(void *self);
    void *self;
};

struct xfs {
    struct bcache *cache;
    /* NULL until the composition root installs one. */
    const struct xfs_clock *clock;
    uint64_t dblocks;     /* blocks in the filesystem */
    uint64_t rootino;
    uint64_t logstart;    /* the internal log's first block, 0 when external */
    /* **Where the log actually is**, which is not always this filesystem's
     * own device.
     *
     * An *internal* log is a run of blocks inside the filesystem, and
     * `log_cache` is the filesystem's own cache with `log_base` the byte
     * offset of `logstart`. An **external** log is a whole separate device
     * — `sb_logstart` reads zero and the log begins at that device's first
     * byte — so `log_cache` is somebody else's cache and `log_base` is 0.
     *
     * Keeping both as a cache and an offset means every reader of the log
     * is written once: the check, the replay and the writer all take the
     * device from here and none of them knows which kind it is. The
     * alternative — a branch at each of the four places that computes a log
     * address — is four places to forget. */
    struct bcache *log_cache;
    uint64_t log_base;
    /* The log is on a device that has not been attached, so it cannot be
     * read: the filesystem is still readable and must not be written, for
     * the same reason a dirty log makes it read-only. */
    bool log_detached;
    /* **Where the log goes on.** The next record is written at `log_head`
     * in cycle `log_cycle`; `log_last` is the newest record and `log_tail`
     * the block its tail names, where recovery starts. Found by the log
     * check at mount and moved by every record written after it — the log
     * is a ring, and a writer that always started at block 0 left a log
     * Linux had wrapped looking dirty, and its own replay walked from block
     * 0 instead of from the tail. All four are in 512-byte basic blocks. */
    uint64_t log_head;
    uint64_t log_tail;
    uint64_t log_last;
    uint32_t log_cycle;
    /* **Records whose in-place blocks may not be on the device yet.** Set
     * by the first transaction after the log was last made clean, with
     * `log_open_lsn` that record's LSN — the tail every later record names,
     * so a replay after a crash starts there and not at the newest record.
     * Cleared when a checkpoint (xfs_flush) has written the cache back:
     * only then may an unmount record say the log is clean. */
    bool log_open;
    uint64_t log_open_lsn;
    /* The id of the transaction being written, and how many the log has
     * open. **Each transaction has an id of its own**: the replay applies the
     * items of committed ids, and with one id for all (as until 2026-12-24) a
     * transaction cut off before its commit would be applied because an
     * earlier one had committed. The count forces a checkpoint before a log
     * holds more than the replay keeps track of. */
    uint32_t log_tid;
    uint32_t log_open_txns;
    /* What a record's length is rounded up to, in basic blocks: the log's
     * stripe unit, or its sector size if larger. Linux pads every record so,
     * which keeps the head aligned for a drive with 4 KiB sectors. */
    uint32_t log_roundoff;
    /* Quotas: which kinds this filesystem counts and enforces, and the
     * three files that hold the records. The inode numbers are **zero on a
     * fresh quota filesystem** — `mkfs.xfs` records the intent and a kernel
     * makes the files on first mount — so zero means "not yet", not "no". */
    uint64_t uquotino;
    uint64_t gquotino;
    uint64_t pquotino;
    uint16_t qflags;
    /* **Charging a quota writes the quota file**, and writing a file
     * charges a quota. Today that cannot recurse, because a charge only
     * ever rewrites a record that already exists inside the file and so
     * never asks the allocator for a block — but that is a property of the
     * current code, not of the design, and the day a quota file has to grow
     * it would recurse until the stack ran out. This says no instead. */
    bool charging_quota;
    /* The **realtime subvolume**: a second device holding file data only,
     * with no metadata of its own. A file marked realtime has its extents
     * on it, and they look exactly like any other extents — so a reader
     * that ignored the flag would fetch the right block numbers from the
     * wrong device and hand back whatever the data device holds there.
     *
     * `rt_cache` is NULL until the device is attached, which makes a
     * realtime file's *data* unreadable while leaving the rest of the
     * filesystem entirely usable: unlike the log, this is per-file and so
     * does not justify refusing writes everywhere. */
    struct bcache *rt_cache;
    uint64_t rblocks;
    uint64_t rextents;
    uint64_t rbmino;
    /* **The bitmap inode, read into the filesystem rather than onto a
     * stack.** Four functions here opened it, each with its own copy on its
     * own frame — so the same inode was read from disk four times, and with
     * a 1024-byte inode each of those frames crossed the 1 KiB limit. One
     * field serves all four: fewer reads, and the largest object this code
     * handles is no longer on anybody's stack. It is refilled on every
     * `open_bitmap`, so it is exactly as fresh as the copies it replaced. */
    struct xfs_inode rbm_inode;
    /* The quota file currently being read, for the same reason: three
     * functions opened one onto their own frames. One slot is enough
     * because a charge touches one kind at a time — `xfs_quota_charge_all`
     * loops over the kinds rather than holding three at once — and it is
     * refilled per call, so it is as fresh as the copies it replaced. */
    struct xfs_inode quota_inode_buf;
    /* **How many charges went past a soft limit.** The grace period a soft
     * limit starts cannot be timed on this board — see `over_limit` — so the
     * limit is not enforced; counting the crossings is what stops the
     * information being thrown away entirely. An operator who sees this
     * climb knows an owner is over their allowance, which is the whole
     * purpose of a soft limit, without the kernel pretending to a deadline
     * it cannot keep. */
    uint32_t quota_soft_exceeded;
    uint32_t quota_grace_started;
    uint32_t quota_grace_expired;
    uint64_t rsumino;
    struct xfs_inode rsum_inode; /* the summary's inode, read when it is rebuilt */
    uint32_t rextsize;
    /* **Which on-disk format this is**, and the sizes that follow from it.
     *
     * A v4 filesystem is the same filesystem with shorter headers and no
     * checksums, so these are the handful of numbers the whole difference
     * reduces to. They are fields rather than macros because every reader
     * already has the filesystem in hand, and a macro cannot ask. */
    bool v5;
    uint32_t dinode_size;     /* the inode core: 176 on v5, 100 on v4 */
    uint32_t dir_data_hdr;    /* a directory data block's header */
    uint32_t da_hdr;          /* a hash-tree node or leaf block's */
    uint32_t dir_free_hdr;    /* a directory free block's */
    uint32_t btree_hdr;       /* a short-form b-tree block's: 56 or 16 */
    /* Where a hash-tree block's count and level sit: **immediately after
     * the blkinfo**, which is 56 bytes on v5 and 12 on v4. Not derivable
     * from `da_hdr`, because the v5 header pads to 64 and the v4 one does
     * not — so they are their own numbers rather than an arithmetic trap. */
    uint32_t da_count;
    uint32_t da_level;
    /* An attribute leaf's header. Every field in it sits at a fixed offset
     * from the end of the blkinfo, so one base carries them all: `count`
     * there, `usedbytes` +2, `firstused` +4, `holes` +6, the free map +8.
     * Only the header's total length needs its own number, because v5 pads
     * it to a multiple of eight and v4 does not. */
    uint32_t attr_base;
    uint32_t attr_hdr;
    /* This filesystem predates `attr2`, so the attribute fork's offset
     * inside an inode was fixed by `mkfs` and may not move. Reading is
     * unaffected; growing an attribute fork is refused. */
    bool attr_fixed_fork;
    /* **This filesystem has a free-inode b-tree.** It is a v5 feature, and
     * on v4 `agi_free_root` is not merely zero — it is *past the end of the
     * AGI as v4 defined it* (the structure stops at 296; the field is at
     * 328), so reading it returns whatever follows in the sector. Every
     * path that touches the tree has to ask first. */
    bool has_finobt;
    /* **Where the search for a free inode starts** on a filesystem with no free-inode tree (2027-01-02): every
     * chunk of group `ino_hint_ag` that begins below `ino_hint_start` is full. The inode tree was walked from
     * its first record for every inode taken, a tree search a chunk: 95 of them for each file made on a
     * filesystem of 120 chunks. Zero at a mount (the whole walk, once); lowered when an inode below it is
     * freed or a chunk below it added, so the inode taken is the same as before. */
    uint32_t ino_hint_ag, ino_hint_start;
    bool sparse_inodes; /* inode b-tree records carry a hole mask (`SPINODES`) */
    bool inobt_counts;  /* the AGI counts the inode trees' blocks (`INOBTCNT`) */
    bool has_rmapbt;    /* every block in use is in the reverse map, which writes keep */
    bool has_reflink;   /* files may share blocks; one flagged as sharing is not rewritten */
    uint64_t dir_leaf_block; /* directory data lives below this logical block */
    uint64_t dir_free_block; /* and the free blocks of a node directory above */
    uint32_t blocksize;
    uint32_t sectsize;
    uint32_t inodesize;
    uint32_t inopblock;
    uint32_t agblocks;
    uint32_t agcount;
    uint32_t logblocks;
    uint32_t dirblocks;    /* blocks per directory block (1 << sb_dirblklog) */
    uint32_t dirblocksize; /* and that in bytes, which is what parsing uses */
    uint32_t inoalign;     /* a new inode chunk starts at a multiple of this block */
    uint8_t blocklog;
    uint8_t inopblog;
    uint8_t agblklog;
    uint8_t uuid[16];     /* what metadata blocks must carry */
    /* The filesystem's label (`sb_fname`), NUL-terminated here.
     *
     * On disk it is twelve bytes and **not terminated when all twelve are
     * used**, so it is copied rather than pointed at. It is what decides
     * where a volume is mounted: `ROOT` is the root filesystem and anything
     * else is a volume under `/volumes`. */
    char label[XFS_LABEL_BYTES];
    /* The log held uncommitted work when this was mounted, so the newest
     * transactions are not in the metadata. The filesystem is readable and
     * **must not be written**: replaying the log is what would make it
     * writable, and until then a write would build on a state the log says
     * is already superseded. */
    bool log_was_dirty;
    /* The log was dirty and **was replayed**, so the filesystem is clean
     * and writable. Distinct from `log_was_dirty`, which stays true: one
     * says what was found, the other what was done about it. */
    bool log_replayed;
    /* Refuses to replay, so that a test can show the read-only fallback is
     * still reached — the behaviour every unclean filesystem had until
     * replay existed, and the one a kernel falls back to when it meets a
     * log item it does not understand. */
    bool no_replay;
    /* Makes a checkpoint (xfs_flush) write the cache back **without** the
     * unmount record after it, which is what a power cut just after a flush
     * leaves — the transactions are in the log and in place, and nothing
     * says the filesystem was put down. (A crash *before* the flush needs
     * no switch: transactions leave the log dirty until one.) Stays set
     * until cleared.
     *
     * Here so that a test can produce a genuinely dirty log on a filesystem
     * `mkfs.xfs` made, rather than one hand-damaged by a fixture script. A
     * hand-damaged log proves the parser; a log this kernel wrote and then
     * failed to close proves the path a real machine takes. */
    bool skip_unmount_record;
    /* Leaves the COMMIT_TRANS off the next logged transaction: the shape of
     * a record cut off mid-transaction, which replay must not apply. A test
     * switch, cleared once used. */
    bool skip_commit_record;
    /* **Policy: mount a filesystem whose superblock says `NEEDSREPAIR`**,
     * which is otherwise refused — so that `xfs_repair` can run on it. Set by
     * the caller before `xfs_mount` and kept across its reset, like
     * `no_replay`. */
    bool repair_mount;
    /* The superblock carries `NEEDSREPAIR`: found at mount, or set since by
     * corruption met at run time (R1). Cleared by a repair that finished. */
    bool needs_repair;
    /* A repair is walking the filesystem: the corruption it meets is its
     * work, not a reason to flag the superblock again. */
    bool repairing;
    bool ftype;           /* directory entries carry a type byte */
    bool mounted;
    /* The filesystem uses read-only-compatible features the writer does not
     * maintain, so it can be read but must never be written: a writer is
     * what those features place obligations on. `xfs_writable` refuses on
     * it, which is the enforcement of the promise `check_features` makes
     * when it allows the mount. (Reverse mapping and reflink were the two;
     * both are kept now.) */
    bool write_refused;
    /* The inode's extent counts are 64-bit and live at different offsets
     * (`XFS_DI_BIG_NEXTENTS`). From the superblock, because it is a property
     * of the filesystem and not of an inode. */
    bool big_extent_counts;
    /* **How each lookup was answered**, because the two paths are
     * indistinguishable from their results. A name found through the hash
     * index and a name found by walking every entry return the same inode,
     * so a test of the index that does not look at these numbers passes
     * just as happily when the index is never used — which is how it was
     * nearly shipped unexercised. */
    uint64_t hash_lookups;
    uint64_t walked_lookups;
    /* Chunks of inodes added because every existing one was full. Counted
     * for the same reason the lookup paths are: a test that creates enough
     * files to need one passes identically if the allocator happened not to
     * need one, so the number is the only thing that says the path ran. */
    uint64_t inode_chunks_added;
    /* Directories that changed shape, by the shape they reached. Counted
     * for the third time for the same reason: a directory that grew and one
     * that never had to look identical from outside, so a test of the
     * growth passes either way unless it reads these. */
    uint64_t grew_to_block;
    uint64_t grew_to_leaf;
    uint64_t grew_to_node;
    /* Leaves split because they filled, which is the step that makes node
     * format grow rather than merely exist. The conversion alone makes two
     * leaves, so a directory that never needed a third never ran it. */
    uint64_t leaf_splits;
    /* Attribute forks moved out of the inode into a leaf block. Counted
     * because an attribute set that happened to fit inside the inode would
     * exercise none of that path while passing every check. */
    uint64_t attrs_to_leaf;
    /* Data blocks added to a directory that had filled the ones it had. */
    uint64_t dir_blocks_added;
    /* Allocations answered by a group other than the one asked for. Zero
     * means the search never had to leave its first choice, so a test of
     * that search proved nothing. */
    uint64_t alloc_other_group;
    /* Keeps the allocator inside the group it was asked for — the old
     * behaviour, kept so that a test can prove the search matters instead
     * of asserting it. `MADV_DONTNEED` cost this project three attempts at
     * one claim for want of exactly this. */
    bool single_group;
    /* **A file that said how large it will be** (xfs_expect_size): its inode
     * and that size in blocks. One at a time, in memory only. While it grows
     * a new run of it is placed in a free extent that can hold the rest. */
    uint64_t expect_ino, expect_blocks;
    uint32_t place_for; /* while a run is being placed: the blocks its free extent should hold; 0: the run's own */
    /* Where a directory block that spans several filesystem blocks is
     * gathered. Per filesystem rather than a module static, so that nothing
     * about reading a directory depends on there being one mount or one
     * thread — and unused when a directory block is a single filesystem
     * block, which is the default geometry. */
    /* **Scratch, shared between mounts, not owned by one.** A directory
     * block being parsed or built, and the hash pairs of a block directory
     * mid-conversion.
     *
     * Pointers into the volume's scratch (`xfs_set_scratch`; the module's
     * one for a tool that gives none), set at mount. Live only inside one
     * directory operation, under the volume lock: a reader that would gather
     * here takes it exclusive. Per volume, not per operation — so two writers
     * in one volume could not both use it, which is one reason writers still
     * hold the volume exclusive (L3). */
    uint8_t *dirblock;
    /* The hash pairs of a block directory, while it is being converted to
     * leaf format: they have to be held somewhere while the block they came
     * from is rewritten as data, and `dirblock` is that block.
     *
     * **Bounded by what a block directory can hold**, which is one pair per
     * entry and an entry is at least sixteen bytes — so a quarter of the
     * block, in eight-byte pairs, is the ceiling. Here rather than on a
     * stack because the frame guard refused it twice, which is the rule
     * about kernel stacks doing its job. */
    uint8_t *dirpairs;
    /* **The volume's lock (ROADMAP §3 L1)**, installed by `xfs_set_lock` and
     * kept across `xfs_mount`'s reset with the two counts below; NULL: no
     * locking (a host tool, one thread). See "the volume lock" below for who
     * takes it and how. The counts say how this volume holds it now, and are
     * changed only by their holders: under the kernel lock on the board. */
    struct xfs_scratch *scratch; /* xfs_set_scratch's; NULL: the module's one. Kept by xfs_mount */
    struct rwlock *lock;
    uint32_t lock_shared_here;   /* shared holds of `lock` made for this volume */
    bool lock_exclusive_here;    /* `lock` held exclusive for this volume */
    /* R1 met under a shared hold: the flag is written when that holder
     * leaves, under the lock taken exclusive (`xfs_leave`). */
    bool repair_flag_pending;
    uint64_t repair_flag_ino; /* the inode that set it, for the report line */
};


/* The type byte a directory entry carries when the filesystem has the
 * ftype feature; XFS_DIR3_FT_UNKNOWN when it does not, and a caller must
 * then read the inode to find out. These are the format's numbers. */
#define XFS_DIR3_FT_UNKNOWN 0u
#define XFS_DIR3_FT_REG     1u
#define XFS_DIR3_FT_DIR     2u
#define XFS_DIR3_FT_CHRDEV  3u
#define XFS_DIR3_FT_BLKDEV  4u
#define XFS_DIR3_FT_FIFO    5u
#define XFS_DIR3_FT_SOCK    6u
#define XFS_DIR3_FT_SYMLINK 7u

/* One directory entry, as a listing sees it. name points into a cached
 * block and is **not** NUL-terminated: copy it if it must outlive the
 * callback. */
struct xfs_dirent {
    uint64_t ino;
    const char *name;
    uint32_t name_len;
    uint8_t type; /* XFS_DIR3_FT_*, UNKNOWN when the filesystem has no types */
};

/* A listing callback. Returning anything but KERR_OK stops the walk and
 * becomes xfs_dir_list's result, which is how a lookup stops early. */
typedef int (*xfs_dirent_fn)(void *self, const struct xfs_dirent *entry);

/* Reads the superblock and checks every feature flag against what this
 * reader understands, then checks the log is clean.
 *
 * KERR_OK, or: KERR_INVAL for something that is not XFS or not v5,
 * KERR_NOTSUP for a feature we refuse (the log says which), KERR_IO for a
 * structure that failed its checksum, KERR_BUSY-shaped KERR_NOTSUP for a
 * dirty log. The filesystem is left unmounted on any failure. */
/* **Where a checkpoint is**, told to whoever asks (the kernel's lock
 * instrument: which part of an `fsync` the time is in). */
#define XFS_STEP_NONE 0u   /* over */
#define XFS_STEP_LOG 1u    /* the log's blocks to the device */
#define XFS_STEP_BLOCKS 2u /* every other dirty block */
#define XFS_STEP_LET_GO 3u /* the transactions' blocks let go */
#define XFS_STEP_CLOSE 4u  /* the unmount record that closes the log */
#define XFS_STEP_GROW 5u   /* a file write: blocks for what lies past its end */
#define XFS_STEP_BLOCKS_OF_A_WRITE 6u /* each block made writable and filled */
#define XFS_STEP_SIZE 7u   /* the new length recorded */
#define XFS_STEP_COMMIT 8u /* a transaction's blocks sealed and put in the log */
#define XFS_STEP_TXN_SEAL 9u      /* a transaction's blocks given their checksums */
#define XFS_STEP_TXN_LOG 10u      /* its record built and put in the log's cache */
#define XFS_STEP_TXN_LET_GO 11u   /* its blocks let go */
#define XFS_STEP_LOG_PACK 13u     /* a record's header and its sectors' cycle words */
#define XFS_STEP_LOG_SEAL 14u     /* the record's checksum */
#define XFS_STEP_LOG_STORE 15u    /* the record into the log's cache */
#define XFS_STEP_OPERATION 12u    /* an operation's own work, from its transaction's beginning to its commit */
void xfs_set_step_hook(void (*hook)(uint32_t step));
void xfs_step(uint32_t which); /* for the transaction code: the same hook */
/* Transactions committed and the blocks they held, since the start. */
void xfs_txn_sizes(uint64_t *commits, uint64_t *blocks);
/* A transaction logs each block whole (`on`: as it was, the control) or the chunks that changed since the log
 * last had the block (the default); and the chunks written to the log and left out, since the mount. */
void xfs_log_whole_blocks(bool on);
/* Whether every operation gets a log record of its own at its end, as until 2027-01-01 (the control for
 * operations waiting for the log together, xfs_txn.c); and how many have waited. */
void xfs_log_each_operation(bool on);
uint64_t xfs_txn_waited(const struct xfs *fs);
void xfs_txn_chunks(const struct xfs *fs, uint64_t *logged, uint64_t *spared);

/* **A file's `fsync`**: the log forced to the device and every file's
 * contents written after it; nothing else of a checkpoint. What is in the log is
 * replayed after a power cut, so whatever operations had returned before this
 * call are kept, with the contents they wrote. KERR_INVAL when not mounted. */
int xfs_force_log(struct xfs *fs);

int xfs_mount(struct xfs *fs, struct bcache *cache);

/* The label of the XFS whose superblock is in `sb` (`len` bytes of block 0),
 * without mounting it: true and the label in `out` when the magic says XFS,
 * false and an empty `out` otherwise. Enough to choose a root by label
 * before anything is mounted. */
bool xfs_superblock_label(const uint8_t *sb, uint32_t len, char out[XFS_LABEL_BYTES]);

/* Installs the wall clock. Called from the composition root before anything
 * can charge a quota — a port installed late is a port that was not
 * installed, which this tree has paid for twice. */
void xfs_set_clock(struct xfs *fs, const struct xfs_clock *clock);

/* How many charges were refused because a grace period had expired, and how
 * many started one. Reported rather than silent: a refusal a user cannot see
 * the reason for is a filesystem that appears broken. */
uint32_t xfs_quota_grace_expired(const struct xfs *fs);
uint32_t xfs_quota_grace_started(const struct xfs *fs);

/* Reads one inode by number. KERR_NOENT when it is outside the
 * filesystem, KERR_IO when it fails its checks, KERR_NOTSUP for a format
 * this reader does not walk. */
int xfs_inode_read(struct xfs *fs, uint64_t ino, struct xfs_inode *out);

/* Walks a directory, calling fn for every entry including "." and "..".
 * KERR_NOTDIR when the inode is not a directory. */
int xfs_dir_list(struct xfs *fs, const struct xfs_inode *dir, xfs_dirent_fn fn, void *self);

/* Finds one name in a directory. KERR_NOENT when it is not there. */
int xfs_dir_lookup(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t len,
                   uint64_t *ino);

/* Resolves an absolute path ("/" is the root). Symbolic links are not
 * followed: a link is returned as itself. */
int xfs_path_lookup(struct xfs *fs, const char *path, struct xfs_inode *out);

/* Reads from a regular file, or a symbolic link's target. *got is how much
 * arrived, which is short at end of file and zero at or past it. A hole, and
 * an extent that was allocated but never written, read as zeroes.
 * KERR_ISDIR for a directory — its bytes are structure, not content, and
 * xfs_dir_list is how they are read. */
/* What a listing reports for one attribute: its stored name (without the
 * namespace prefix), **the namespace alone**, and how long its value is.
 *
 * The namespace, not the raw flag byte. `XFS_ATTR_LOCAL` says where the
 * value is kept and is set in a leaf block but not in a shortform fork — so
 * a caller comparing the whole byte sees a `user.` attribute appear to
 * change namespace the moment its fork outgrows the inode. The first
 * consumer of this callback did exactly that and the board caught it, which
 * is reason enough to hand out the thing callers actually mean. */
typedef int (*xfs_attr_fn)(void *self, const uint8_t *name, uint32_t namelen,
                           uint8_t flags, uint32_t valuelen);

/* Extended attributes. Names are Linux's — `user.foo`, `trusted.foo`,
 * `security.foo` — and the namespace is translated to the flag XFS stores,
 * because XFS does not keep the prefix in the name.
 *
 * Shortform is read **and written**: it lives inside the inode, so a set
 * needs no block. The leaf format is read only, and `xfs_attr_set` answers
 * `KERR_NOSPC` when the inode is full rather than building a half-finished
 * leaf. A value kept in blocks of its own is reported as present and
 * refused on read. */
/* One quota record, as the three quota files hold them.
 *
 * Block counts are in filesystem blocks and inode counts are inodes, which
 * is how the format stores them: converting to bytes here would be a choice
 * a caller might disagree with, and the block size is right there. */
struct xfs_dquot {
    uint32_t id;
    uint8_t type;
    uint64_t blocks_hard;
    uint64_t blocks_soft;
    uint64_t inodes_hard;
    uint64_t inodes_soft;
    uint64_t blocks_used;
    uint64_t inodes_used;
    uint64_t rt_blocks_hard;
    uint64_t rt_blocks_soft;
    uint64_t rt_blocks_used;
};

/* Whether a kind of quota is counted, and whether it is actually refused.
 *
 * Two questions, not one: a filesystem can account without enforcing, which
 * is what `-m uquota` gives until somebody sets a limit. A caller that
 * treated "accounted" as "enforced" would report limits that are not
 * applied. */
/* How many charges went past a soft limit without reaching the hard one.
 * Soft limits are not enforced here — the grace period needs a wall clock
 * this board does not have — so this count is what carries the information
 * a soft limit exists to give. */
uint32_t xfs_quota_soft_exceeded(const struct xfs *fs);

bool xfs_quota_accounted(const struct xfs *fs, uint8_t type);
bool xfs_quota_enforced(const struct xfs *fs, uint8_t type);

/* One id's record. `KERR_NOTSUP` when this filesystem does not count that
 * kind, `KERR_NODEV` when it does but the file has not been made yet (which
 * is every freshly formatted quota filesystem), and `KERR_NOENT` for an id
 * with no record — a quota file is sparse and most ids are holes. */
int xfs_quota_get(struct xfs *fs, uint8_t type, uint32_t id, struct xfs_dquot *out);

/* Charges an owner for blocks and inodes, or refuses with `KERR_DQUOT`.
 *
 * **Enforcement and accounting are separate.** A filesystem that only
 * accounts still has its counts updated; only one that enforces refuses.
 * A negative amount gives space back and can never be refused.
 *
 * The counts are written straight to the quota file, the same way this
 * writer already updates `agf_freeblks` and the inode b-trees — so a crash
 * between the allocation and the charge leaves the count stale, exactly as
 * it leaves the group's free-block count stale, and `xfs_repair`
 * recalculates both. That is the existing bargain of this write path, not a
 * new one quotas introduce.
 *
 * Only the **hard** limit refuses. A soft limit begins a grace period,
 * which needs a clock this kernel does not keep, so it is read and reported
 * but never acted on. A hard limit of zero means *no* limit, which is the
 * format's convention and the reverse of how the number reads. */
int xfs_quota_charge(struct xfs *fs, uint8_t type, uint32_t id, int64_t blocks, int64_t inodes);

/* The same, for every kind the filesystem counts. All three or none: a
 * refusal from the third gives back what the first two were charged.
 *
 * `_ids` is the general one and `_all` the facade that reads the ids off an
 * inode — creation has no inode yet, which is why both exist. */
int xfs_quota_charge_ids(struct xfs *fs, uint32_t uid, uint32_t gid, int64_t blocks,
                         int64_t inodes);
int xfs_quota_charge_all(struct xfs *fs, const struct xfs_inode *ip, int64_t blocks,
                         int64_t inodes);

/* Says what the filesystem asks for, at mount. */
void xfs_quota_report(const struct xfs *fs);

/* The realtime bitmap: a plain file on the **data** device holding one bit
 * per realtime extent, in which **a set bit means free**.
 *
 * That polarity is the opposite of most bitmaps and is why these are named
 * rather than exposed: a caller that assumed 1 = used would see a fresh
 * subvolume as entirely full. */
bool xfs_rt_extent_is_free(struct xfs *fs, uint64_t n);
int xfs_rt_free_extents(struct xfs *fs, uint64_t *out);

/* Takes a run of `count` free realtime extents, first fit, and returns the
 * first one's number. All of it or none — a half-marked run is a bitmap
 * that disagrees with the inodes. */
int xfs_rt_alloc(struct xfs *fs, uint64_t count, uint64_t *start);
int xfs_rt_release(struct xfs *fs, uint64_t start, uint64_t count);

/* Gives the filesystem its **realtime** device, so that files marked
 * realtime can be read.
 *
 * Nothing in the superblock names it, exactly as with an external log —
 * Linux is told with `-o rtdev=`. Until it is attached, a realtime file's
 * data reads as `KERR_NODEV` and everything else works: the realtime
 * device holds file contents and no metadata, so its absence costs those
 * files and nothing more. */
int xfs_attach_rt(struct xfs *fs, struct bcache *rt);

/* Gives the filesystem the device its **external** log lives on.
 *
 * A filesystem whose `sb_logstart` is zero keeps its log on a separate
 * device, which nothing in the superblock names — Linux is told with
 * `-o logdev=`, and this is the equivalent. Until it is attached the log
 * cannot be read, so the filesystem mounts **read-only**: refusing it
 * outright would make a configuration somebody chose deliberately look like
 * a corrupt disk, and writing to it without being able to read its log
 * would be worse than either.
 *
 * Attaching checks the log and, if it is clean or can be replayed, lifts
 * the restriction — so the ordinary sequence is mount, attach, write. */
int xfs_attach_log(struct xfs *fs, struct bcache *log);

int xfs_attr_get(struct xfs *fs, const struct xfs_inode *ip, const char *name,
                 uint32_t namelen, uint8_t *out, uint32_t room, uint32_t *valuelen);
int xfs_attr_list(struct xfs *fs, const struct xfs_inode *ip, xfs_attr_fn fn, void *self);
int xfs_attr_set(struct xfs *fs, const struct xfs_inode *ip, const char *name,
                 uint32_t namelen, const uint8_t *value, uint32_t valuelen, uint64_t now_s);
int xfs_attr_remove(struct xfs *fs, const struct xfs_inode *ip, const char *name,
                    uint32_t namelen, uint64_t now_s);

int xfs_file_read(struct xfs *fs, const struct xfs_inode *ip, uint64_t off, void *buf, uint32_t len,
                  uint32_t *got);

/* Writes into a regular file, within what it already has allocated.
 *
 * *put is how much was written. A write that would need metadata changed
 * is refused with nothing written: KERR_NOSPC past the end of the file,
 * KERR_NOTSUP into a hole or an extent that was allocated but never
 * written (both would mean allocating or converting, which needs the
 * journal), KERR_ROFS on a read-only device, KERR_ISDIR for a directory.
 *
 * The write goes through the buffer cache and is not durable until
 * xfs_flush. */
/* Creates a regular file called name in dir, and gives back its inode
 * number. mode is the permission bits; now_s is the wall clock, because a
 * filesystem does not have one of its own.
 *
 * It needs a filesystem that already has room: an inode free in a chunk
 * that will still have one afterwards, and a parent directory that still
 * lives inside its own inode. Each limit answers with its own errno rather
 * than being worked around — KERR_NOSPC, KERR_NOTSUP, KERR_EXIST — because
 * the alternative is a btree operation this does not implement, and a
 * half-done btree is worse than a refusal (core/xfs/xfs_create.c). */
int xfs_create(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t namelen, uint16_t mode,
               uint64_t now_s, uint64_t *ino_out);

/* Makes an empty directory called `name` inside `dir`.
 *
 * **Not `xfs_create` with a directory's mode.** A directory needs a
 * shortform fork naming its parent, a link count of two (its own `.` as
 * well as its parent's entry), and its parent's count raised for the `..`
 * that now points back. An inode with the mode and none of the rest is what
 * `xfs_repair` calls a corrupt directory and offers to delete. */
int xfs_mkdir(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t namelen,
              uint64_t now_s, uint64_t *ino_out);

/* Removes a regular file called name from dir.
 *
 * It refuses what it cannot do cleanly rather than doing it badly: a file
 * that owns blocks (they would be leaked), a directory, a hard link, a
 * parent that has outgrown its inode, and a chunk the free-inode tree does
 * not describe (core/xfs/xfs_free.c). */
/* A second name for an existing file, in a directory that still fits in its
 * inode. KERR_PERM for a directory — a second name for one makes a cycle —
 * and KERR_EXIST when the name is taken. */
int xfs_link(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t namelen,
             uint64_t ino, uint64_t now_s);

/* Moves a name, replacing whatever is at the destination. A directory may
 * be renamed within its own parent but not moved to another, because its
 * `..` and both parents' link counts would then be wrong (KERR_NOTSUP). */
/* Makes a symbolic link called `name` in `dir`, holding `target`.
 *
 * The target lives inside the inode (`LOCAL` format), which is what XFS does
 * for a short one. A target too long for the literal area needs its own data
 * block with an `XSLM` header, which this does not write: it answers
 * KERR_NAMETOOLONG rather than leaving a structure xfs_repair has to clean
 * up. KERR_INVAL for an empty target, since a link to nothing is not a link.
 *
 * Reading one back needs nothing special — `xfs_file_read` already accepts a
 * link inode and a LOCAL fork (core/xfs/xfs_symlink.c). */
int xfs_symlink(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t namelen,
                const char *target, uint32_t targetlen, uint64_t now_s, uint64_t *ino_out);

/* The longest symlink target that fits inside an inode here: it depends on
 * the inode size, so a caller that must refuse one can say by how much. */
uint32_t xfs_symlink_max(const struct xfs *fs);

/* What `statfs` reports: blocks and inodes, total and free.
 *
 * A struct rather than six out-parameters because they are read together
 * from one superblock and a caller wanting one of them still pays for the
 * block read. */
struct xfs_counters {
    uint64_t blocks;
    uint64_t free_blocks;
    uint64_t inodes;
    uint64_t free_inodes;
    uint32_t blocksize;
};

/* Reads those counters from the superblock, which is where the allocator
 * keeps them current (core/xfs/xfs_attrs.c). */
int xfs_counters(struct xfs *fs, struct xfs_counters *out);

/* Sets an inode's access and modification times. `ctime` is set to the later
 * of the two rather than taken from the caller: it records when the inode
 * last changed, and letting it be backdated would let a modified file claim
 * it had not been touched. */
int xfs_utimes(struct xfs *fs, const struct xfs_inode *ip, uint64_t atime_s, uint64_t mtime_s,
               uint64_t now_s);

/* An inode's access, modification and change times, in seconds since the
 * Unix epoch, whichever encoding (classic or bigtime) the inode uses. */
int xfs_times(struct xfs *fs, const struct xfs_inode *ip, uint64_t *atime_s, uint64_t *mtime_s,
              uint64_t *ctime_s);

/* Makes a regular file `size` bytes long, freeing whatever it no longer
 * needs.
 *
 * Growing makes a hole rather than allocating: a hole in XFS is the absence
 * of an extent, so `truncate(f, 1 << 30)` writes one number instead of a
 * gigabyte. Shrinking frees the blocks past the new end, rounded **up** to a
 * block — truncating a 100-byte file to 1 byte must not free the block the
 * surviving byte is in.
 *
 * KERR_NOTSUP for a b-tree fork, because rewriting one in place is separate
 * work, and for a realtime file, whose blocks come from the realtime bitmap
 * rather than an allocation group (core/xfs/xfs_truncate.c). */
int xfs_truncate(struct xfs *fs, struct xfs_inode *ip, uint64_t size, uint64_t now_s);

/* The sentinel `chown(2)` uses for "leave this one alone". */
#define XFS_OWNER_UNCHANGED 0xffffffffu

/* Sets an inode's permission bits. The file-type bits are preserved from
 * disk and the caller's are masked away, which is what chmod(2) means — a
 * caller passing a whole mode word cannot turn a directory into a file. */
int xfs_chmod(struct xfs *fs, const struct xfs_inode *ip, uint32_t mode, uint64_t now_s);

/* Sets an inode's owner and group. `XFS_OWNER_UNCHANGED` for either leaves
 * that one as it is, which is chown(2)'s convention (core/xfs/xfs_attrs.c). */
int xfs_chown(struct xfs *fs, const struct xfs_inode *ip, uint32_t uid, uint32_t gid,
              uint64_t now_s);

int xfs_rename(struct xfs *fs, const struct xfs_inode *olddir, const char *from, uint32_t fromlen,
               const struct xfs_inode *newdir, const char *to, uint32_t tolen, uint64_t now_s);

/* Removes the empty directory `name` from `dir` — rmdir(2). KERR_NOTEMPTY
 * when it holds anything but "." and "..", KERR_NOTDIR for a file, KERR_INVAL
 * for "." or "..". The parent loses the link the child's ".." held. */
int xfs_rmdir(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t namelen,
              uint64_t now_s);

int xfs_unlink(struct xfs *fs, const struct xfs_inode *dir, const char *name, uint32_t namelen,
               uint64_t now_s);

int xfs_file_write(struct xfs *fs, struct xfs_inode *ip, uint64_t off, const void *buf,
                   uint32_t len, uint32_t *put);

/* Makes everything written durable, and then says so in the log: the log
 * blocks first (write-ahead), then the rest of the cache, then — when any
 * transaction was logged since the last time — an unmount record, flushed,
 * which is what marks the log clean (xfs_log_checkpoint). Until this runs
 * a logged change leaves the log dirty, so a crash is replayed. */
int xfs_flush(struct xfs *fs);

/* A trim's range, in filesystem blocks counted from the start of the device
 * (`FITRIM`'s byte range, divided by the block size), and the shortest free
 * extent worth a discard. */
struct xfs_trim_range {
    uint64_t start;
    uint64_t len;
    uint64_t minlen;
};

/* Discards every free extent in the range that is at least minlen blocks
 * long, after flushing; *trimmed is how many blocks that reached, also on
 * failure. KERR_NOTSUP on a device that cannot discard, KERR_ROFS on a
 * read-only mount, KERR_INVAL for a range past the end. */
int xfs_trim(struct xfs *fs, const struct xfs_trim_range *r, uint64_t *trimmed);

/* ── repair (ROADMAP §3 R1–R6; xfs_repair*.c) ─────────────────────────────
 *
 * Group headers and trees checked; a group whose AGF, AGI, free list or a
 * tree fails is rebuilt (R5) from what owns its blocks — every sound inode's
 * forks, its own chunks, and the reverse map's evidence of bad inodes, found
 * by scanning the group when its root is lost. Then every inode verified, a
 * bad one cleared (its blocks found by owner in the reverse map and given
 * back, or its data recovered into `/lost+found`), entries naming a cleared,
 * free or impossible inode removed, unreferenced inodes linked into
 * `/lost+found` by number, link counts recomputed. A damaged secondary
 * superblock, a wrong geometry and every group damaged are refused. */

/* What the caller gives a repair. **The core allocates nothing**: the
 * per-inode table (about three bytes an inode, plus eight a chunk) lives in
 * `arena`, which the composition root takes from wherever it can; too small
 * is `KERR_NOMEM` with `arena_needed` in the report. */
struct xfs_repair_opts {
    bool check_only; /* report what would be done; write nothing at all */
    /* On a volume in use (L3): each directory or inode the repair changes is
     * locked exclusive for the change, so readers holding the volume shared
     * see it before or after (xfs_rp_hold). */
    bool live;
    void *arena;
    uint64_t arena_bytes;
    uint64_t now_s; /* for the times of the directories it changes */
};

/* What a repair found, and in check-only mode what it would do. */
struct xfs_repair_report {
    uint32_t header_faults;     /* AGF, AGI, AGFL, secondary superblocks, trees (R2) */
    uint32_t groups_damaged;    /* groups whose headers or trees fail (R5) */
    uint32_t groups_rebuilt;    /* and were (in check-only mode: would be) rebuilt */
    uint32_t chunks_found;      /* inode chunks a damaged group was scanned for */
    uint32_t records_salvaged;  /* reverse-map records of bad inodes kept as evidence */
    uint32_t inodes_unfound;    /* bad inodes whose blocks a lost reverse map hid */
    uint32_t chunks;            /* inode chunks the inode b-trees hold */
    uint64_t inodes_checked;    /* allocated inodes verified (R3) */
    uint32_t inodes_bad;        /* allocated inodes that failed, and were cleared */
    uint32_t free_inodes_reset; /* free inodes in a chunk that were not inodes */
    uint32_t extents_freed;     /* reverse-map records of cleared inodes given back (not
                                 * the recovered files' data, which is kept) */
    uint64_t blocks_freed;
    uint32_t files_recovered;   /* bad inodes whose data became /lost+found/<ino>.recovered */
    uint64_t blocks_recovered;  /* the data blocks those files were given (not freed) */
    uint32_t dirs_salvaged;     /* cleared inodes whose blocks held directory entries */
    uint32_t entries_salvaged;  /* entries in those naming an inode still good */
    uint32_t entries_removed;   /* entries naming a cleared, free or impossible inode */
    uint32_t orphans_linked;    /* inodes no directory named, put in /lost+found */
    uint32_t nlinks_fixed;
    uint32_t dotdot_fixed;
    uint64_t arena_needed;      /* set on KERR_NOMEM */
    const char *refused;        /* why it stopped, when it did */
};

/* The total of what was (or would be) changed. */
uint64_t xfs_repair_fixes(const struct xfs_repair_report *r);

/* Repairs `fs`, which must be mounted (with `repair_mount` when it carries
 * `NEEDSREPAIR`) and, unless `check_only`, writable. `NEEDSREPAIR` is set
 * on disk before the first change and cleared after the last, with a
 * checkpoint (`xfs_flush`) after both — so a repair cut short is run again.
 *
 * KERR_OK: nothing was wrong, or everything found was repaired.
 * KERR_UCLEAN: check-only, and something was found.
 * KERR_NOTSUP: something this does not rebuild (a secondary superblock, the
 * geometry, owners that clash), a v4 filesystem, or a bad inode on a
 * filesystem without the reverse map; `refused` says. KERR_NOSPC: a damaged
 * group with no room for its trees.
 * KERR_NOMEM: the arena is too small. KERR_ROFS: not writable. */
int xfs_repair(struct xfs *fs, const struct xfs_repair_opts *o, struct xfs_repair_report *r);

/* Tells the allocator that inode `ino` will grow to `bytes` (plan K10.11: a
 * defragmenter's copy; `fallocate` with FALLOC_FL_KEEP_SIZE). Nothing is
 * allocated and nothing is written: the file's next runs are only placed
 * where the rest of it has room to follow, where the allocator otherwise
 * takes the smallest free extent that holds one write and so fills every
 * small hole first. The last file to say so is the one remembered. */
void xfs_expect_size(struct xfs *fs, uint64_t ino, uint64_t bytes);

/* Names who is told how far a check or repair is, in thousandths, and what
 * it is doing (a tool's progress bar). One watcher; NULL: nobody. */
void xfs_repair_watch(void (*fn)(void *self, uint32_t permille, const char *what), void *self);

/* ── a mount that repairs first when asked (R6; xfs_repair_boot.c) ─────────
 *
 * What a boot does with each XFS volume it mounts: mount it for repair,
 * then — by `mode` — leave it, check it, or repair it and mount it again
 * normally. A volume that asks for repair (`NEEDSREPAIR`) and is not
 * repaired is left read-only; so is one whose repair refused. Every outcome
 * mounts the volume when its structures can be read at all. */
enum xfs_boot_repair {
    XFS_BOOT_REPAIR_AUTO,  /* repair only a volume flagged `NEEDSREPAIR` */
    XFS_BOOT_REPAIR_FORCE, /* repair every volume */
    XFS_BOOT_REPAIR_CHECK, /* report only; a flagged volume is mounted read-only */
    XFS_BOOT_REPAIR_OFF,   /* never repair; a flagged volume is mounted read-only */
};

/* Where a repair's arena comes from: the core allocates nothing. */
struct xfs_boot_arena {
    void *(*alloc)(void *self, uint64_t bytes); /* zeroed, or NULL */
    void (*release)(void *self, void *p);
    void *self;
};

struct xfs_boot_mount {
    enum xfs_boot_repair mode;
    struct xfs_boot_arena arena;
    const struct xfs_clock *clock; /* installed after every mount made; may be NULL */
    uint64_t now_s;
    uint64_t arena_first;          /* the first arena's size; 0 for 16 MiB */
    uint32_t runs;                 /* out: checks and repairs run, added to */
    struct xfs_repair_report last; /* out: the last run's report */
    int last_rc;                   /* out: and what it answered */
    bool live;                     /* the volume is in use: lock what is changed (L3) */
};

/* Mounts the filesystem on `cache` into `fs` as `b` says; `what` names it
 * in the report lines (`xfs: boot repair: <what>: …`). Whatever `xfs_mount`
 * answers when it cannot be mounted at all; KERR_OK otherwise, read-only or
 * not (`xfs_writable` says). The caller holds the volume lock exclusive when
 * one is installed: a mount rewrites everything a reader would use. */
int xfs_boot_mount(struct xfs *fs, struct bcache *cache, struct xfs_boot_mount *b,
                   const char *what);

/* **The live check (ROADMAP §3 L2): the boot check's passes on a mounted
 * volume while it is in use.** Exactly the run `minikern.xfs_repair=check`
 * makes at boot — the same passes, the same arena retries over `b`'s port,
 * nothing written by the check — over a volume other operations keep using.
 *
 * Under the volume lock taken **shared**: readers go on, writers wait (and,
 * once one waits, so do new readers — `core/rwlock.h`). The cache is flushed
 * (a checkpoint, `xfs_flush`, on a writable volume) and its clean copies
 * dropped *after* the lock is taken, so the check reads what the device holds
 * and nothing dirty can appear while it runs: every writer is outside. A read
 * that meets a corrupt inode meanwhile still answers `EUCLEAN` but does not
 * flag the superblock (`repairing` is the volume's, not the thread's); the
 * check reports that inode itself. The passes use the module-static scratch
 * (the directory gather buffer, the extent-map array, their own walk); that
 * is safe beside the readers a shared hold admits because none of them touches
 * it — its other users are writers, attribute reads and every read of a volume
 * whose directory blocks span several filesystem blocks, all exclusive — and
 * because one check runs at a time on a volume.
 *
 * `*r` and the answer are the boot check's: KERR_OK nothing found,
 * KERR_UCLEAN something found, anything else the check did not finish
 * (`r->refused`). KERR_BUSY: a check is already running on this volume. */
int xfs_check_live(struct xfs *fs, struct xfs_boot_mount *b, const char *what,
                   struct xfs_repair_report *r);

/* **The live repair (ROADMAP §3 L3, B1)**: the boot repair's run on a mounted
 * volume in use, under the volume lock **shared** — every read goes on;
 * writers wait for it to finish. Each directory or inode it changes is locked
 * exclusive for that change (`xfs_repair_opts.live`), and readers take a
 * directory shared to read it (`xfs_dir_list`, `xfs_dir_lookup`), so a reader
 * sees a repaired directory before or after a change, never half-way. A
 * damaged group's headers and trees (R5) are rebuilt without a lock readers
 * take: no read path reads them, and every writer is out. `NEEDSREPAIR` is on
 * the disk from the first write to the last, as at boot, so a repair cut short
 * is finished by the next boot. The answers are the boot repair's;
 * KERR_ROFS for a read-only volume, KERR_BUSY while a check or repair runs. */
int xfs_repair_live(struct xfs *fs, struct xfs_boot_mount *b, const char *what,
                    struct xfs_repair_report *r);

/* ── the volume lock (ROADMAP §3 L1; xfs_lock.c) ───────────────────────────
 *
 * A device that waits for its interrupt lets the kernel lock go, so a second
 * thread can enter the filesystem half-way through another's operation. Every
 * entry the kernel makes into a volume (`kernel/xfsmount.c`, the mounts and
 * unmounts in `kernel/volumes.c` and `kernel/xfsboot.c`) holds its lock from
 * before the first read to after the last write. Nothing in the core takes it
 * except `xfs_check_live` and `xfs_leave`'s upgrade below.
 *
 * **Shared** for an operation that only reads; **exclusive** for one that
 * writes, mounts, unmounts or flushes. A shared entry is taken exclusive
 * instead when the operation would use the module-static scratch (so would a
 * concurrent reader): `fs->dirblock` gathers a directory block spanning
 * several filesystem blocks (`dirblocks > 1`, so every path lookup), and
 * attribute reads use it and static fork buffers always — the kernel's
 * attribute entries take it exclusive. The scratch is per volume
 * (`xfs_set_scratch`), so each volume has its own lock (`kernel/xfsboot.c`);
 * volumes sharing one scratch must share one lock (`xfs_lock_test` shows what
 * a lock per volume over one scratch lets through).
 *
 * Reads that write: **R1** (a corrupt inode met by a reader) flags
 * `NEEDSREPAIR` at once only under an exclusive hold; under a shared one it is
 * left pending and written by `xfs_leave`, which drops the shared hold, takes
 * the lock exclusive, re-checks (still mounted, still unflagged) and writes.
 * There is no atime: reads change no timestamp. The lookup counters are
 * plain increments with no wait inside, one step under the kernel lock.
 *
 * **Objects inside a volume (xfs_objlock.c): groups and inodes.** Below the
 * volume lock, a reader/writer lock per allocation group and per inode, so an
 * operation can hold the volume shared and lock only what it changes — what a
 * live repair (L3) needs to keep the rest of the volume served. They are
 * stripes (`XFS_GROUP_STRIPES`, `XFS_INODE_STRIPES`): group g takes stripe
 * g mod 64, inode i stripe i mod 256, so two objects can share a lock. **The
 * order**, which rules out deadlock: the volume lock first (held, either
 * way), then group stripes ascending, then inode stripes ascending — a total
 * order; for a volume of 64 groups or fewer a group's stripe is its number.
 * An operation keeps what it holds in a `struct xfs_held` and takes each
 * lock through it; one that would break the order is **refused**
 * (`KERR_DEADLK`) and counted (`xfs_lock_order_violations`, must stay 0),
 * never taken. A stripe already held is not taken twice (two objects in one
 * stripe), except shared-to-exclusive, which is refused: an upgrade in place
 * deadlocks two upgraders.
 *
 * **Which writers use them: none yet, and why.** Every writer path changes
 * state the whole volume shares — the superblock's free counts, the log's
 * head and its record, the quota records — and the allocator may leave the
 * group it was asked for (`alloc_other_group`), so no writer can name before
 * it starts the groups it will touch. Until those are split (a log lock, per
 * group counts, an allocator that reserves its group first), every writer
 * holds the volume exclusive, as before. */

/* What one operation holds below the volume lock, in the order taken. */
#define XFS_HELD_MAX 8u

struct xfs_held {
    struct rwlock *lock[XFS_HELD_MAX];
    bool exclusive[XFS_HELD_MAX];
    uint32_t rank[XFS_HELD_MAX];
    uint32_t n;
};

/* Takes group `agno`'s lock (or inode `ino`'s) into `h`. KERR_DEADLK, and
 * counted, when it would break the order, when the volume lock is not held,
 * or for an upgrade; KERR_NOSPC past XFS_HELD_MAX. No lock (fs->lock NULL):
 * nothing taken, KERR_OK. */
int xfs_group_enter(struct xfs *fs, struct xfs_held *h, uint32_t agno, bool exclusive);
int xfs_inode_enter(struct xfs *fs, struct xfs_held *h, uint64_t ino, bool exclusive);

/* Gives back everything `h` holds, newest first. */
void xfs_held_leave(struct xfs_held *h);

/* Object locks refused for breaking the order. Must stay 0. */
uint64_t xfs_lock_order_violations(void);

/* **Each volume's own scratch** (xfs_internal.h, `struct xfs_scratch`): what
 * an operation keeps outside its stack frame. `mem` is `xfs_scratch_bytes()`
 * bytes, 8-aligned, alive as long as the mount; given before the mount and
 * kept across `xfs_mount`. NULL (or never given): the module's one, which
 * every such volume shares — right for a tool with one volume at a time,
 * wrong for two volumes under two locks. */
uint64_t xfs_scratch_bytes(void);
void xfs_set_scratch(struct xfs *fs, void *mem);

/* Gives `fs` its lock; NULL takes it away. Kept across `xfs_mount`. */
void xfs_set_lock(struct xfs *fs, struct rwlock *lock);

/* Enters `fs` to read (shared, or exclusive as above) or to change it. */
void xfs_enter_shared(struct xfs *fs);
void xfs_enter_exclusive(struct xfs *fs);

/* Leaves whichever was entered, writing a pending R1 flag first (above). */
void xfs_leave(struct xfs *fs);

/* How many inode reads and flushes ran on a volume that has a lock without
 * it held — an entry point that forgot it. Must stay 0. Blind spot: an
 * unlocked entry made while another thread holds the lock is not seen. */
uint64_t xfs_unlocked_entries(void);

/* Whether this filesystem may be written at all (the device decides). */
bool xfs_writable(const struct xfs *fs);

/* What kind of thing the inode is. */
bool xfs_is_dir(const struct xfs_inode *ip);
bool xfs_is_reg(const struct xfs_inode *ip);
bool xfs_is_link(const struct xfs_inode *ip);

/* What a new XFS volume is given. */
struct xfs_mkfs_options {
    const char *label;  /* up to 12 characters; NULL or "" for none */
    uint64_t now_s;     /* stamps the root directory */
    uint8_t random[20]; /* the volume's identity (16) and its inodes' generation (4) */
};

/* The smallest device `xfs_mkfs` takes: what `mkfs.xfs` takes, and what
 * four allocation groups and a 64 MiB log need. */
#define XFS_MKFS_MIN_BYTES (300ull * 1048576ull)

/* **Makes an empty XFS volume on `dev`**, everything there before lost.
 *
 * Version 5 (checksums on everything), 4 KiB blocks, 512-byte inodes, four
 * allocation groups, an internal log in the middle one, and the features
 * this writer keeps: the free-inode tree and its counts, file types in
 * directories, timestamps past 2038. No reverse map and no shared extents:
 * they cost a write each and this system makes no snapshots.
 *
 * Laid out where `xfs_repair` works out that `mkfs.xfs` would have put it
 * (the root inode's number is not free to choose), with a zeroed log, which
 * every reader takes as one never written. KERR_INVAL for a device too
 * small, or with blocks that are not 512 to 4096 bytes. Judged by
 * `xfs_repair -n`, then written to by this writer and judged again
 * (mkfs_test). */
int xfs_mkfs(const struct blockdev *dev, const struct xfs_mkfs_options *opt);

#endif
