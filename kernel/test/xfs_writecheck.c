/* xfs_writecheck — applies this kernel's XFS writes to an image `mkfs.xfs`
 * made, so that `xfs_repair -n` can judge them (test/xfs_write_test.sh).
 *
 * The host tests build their filesystems by hand, which proves the writer
 * agrees with this project's reading of the format. Only the vendor's checker
 * proves it agrees with the format, and it needs a real filesystem: so this
 * mounts the image file, does one of everything the writer does, flushes,
 * and leaves the verdict to `xfs_repair`.
 *
 * Usage: xfs_writecheck <image> [step...]; every step when none is named.
 * Exits 0 when every operation succeeded. */
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs.h"
#include "core/xfs/xfs_internal.h"

#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define BS 4096u
#define SLOTS 64u
#define NOW 1761609600u /* 2025-10-28, any fixed instant */

static int image_fd = -1;
static int rt_fd = -1; /* the realtime device's image, when XFS_WRITECHECK_RT names one */

static void must(int rc, const char *what);
static uint8_t cache_mem[SLOTS * BS];
static uint8_t payload[4u * 1024u * 1024u];

static int img_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    ssize_t n = pread(image_fd, buf, (size_t)count * BS, (off_t)(lba * BS));
    return n == (ssize_t)((size_t)count * BS) ? KERR_OK : KERR_IO;
}

static int img_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    ssize_t n = pwrite(image_fd, buf, (size_t)count * BS, (off_t)(lba * BS));
    return n == (ssize_t)((size_t)count * BS) ? KERR_OK : KERR_IO;
}

static int img_flush(void *self) {
    (void)self;
    return fsync(image_fd) == 0 ? KERR_OK : KERR_IO;
}

static int rt_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    ssize_t n = pread(rt_fd, buf, (size_t)count * BS, (off_t)(lba * BS));
    return n == (ssize_t)((size_t)count * BS) ? KERR_OK : KERR_IO;
}

static int rt_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    ssize_t n = pwrite(rt_fd, buf, (size_t)count * BS, (off_t)(lba * BS));
    return n == (ssize_t)((size_t)count * BS) ? KERR_OK : KERR_IO;
}

static int rt_flush(void *self) {
    (void)self;
    return fsync(rt_fd) == 0 ? KERR_OK : KERR_IO;
}

/* Attaches the realtime device XFS_WRITECHECK_RT names, if any. */
static void attach_realtime(struct xfs *fs) {
    static uint8_t rt_mem[16u * BS];
    static struct blockdev rtdev;
    static struct bcache rtcache;
    struct stat st;
    const char *path = getenv("XFS_WRITECHECK_RT");
    if (path == NULL || path[0] == '\0') {
        return;
    }
    rt_fd = open(path, O_RDWR);
    if (rt_fd < 0 || fstat(rt_fd, &st) != 0) {
        perror(path);
        exit(2);
    }
    rtdev = (struct blockdev){.read = rt_read, .write = rt_write, .flush = rt_flush,
                              .block_size = BS, .blocks = (uint64_t)st.st_size / BS};
    must(bcache_init(&rtcache, &rtdev, rt_mem, 16u), "bcache_init (realtime)");
    must(xfs_attach_rt(fs, &rtcache), "attaching the realtime device");
}

/* A discard poisons the blocks rather than zeroing them: this device says
 * nothing of what a discarded block reads as, so a file or a tree block
 * trimmed by mistake comes back as 0xdb — which `must_match` and
 * `xfs_repair` both see — rather than as plausible zeroes. */
static uint64_t discarded_blocks;

static int img_discard(void *self, uint64_t lba, uint32_t count) {
    static uint8_t poison[BS];
    (void)self;
    memset(poison, 0xdb, sizeof poison);
    for (uint32_t i = 0; i < count; i++) {
        if (pwrite(image_fd, poison, BS, (off_t)((lba + i) * BS)) != (ssize_t)BS) {
            return KERR_IO;
        }
    }
    discarded_blocks += count;
    return KERR_OK;
}

/* The kernel's own messages, which say why a step refused. */
static void to_stderr(void *self, const char *buf, size_t len) {
    (void)self;
    (void)fwrite(buf, 1, len, stderr);
}

static const struct console_port console = {.write = to_stderr, .self = NULL};

/* Stops at the first failure, naming the step: the point is the image
 * `xfs_repair` is shown afterwards, and one built past a failed step is not
 * the one the steps describe. */
static void must(int rc, const char *what) {
    if (rc != KERR_OK) {
        fprintf(stderr, "xfs_writecheck: %s failed: %d\n", what, rc);
        exit(1);
    }
}

static void read_inode(struct xfs *fs, uint64_t ino, struct xfs_inode *out) {
    must(xfs_inode_read(fs, ino, out), "reading an inode back");
}

/* A file of `len` bytes, written in `chunk`-byte pieces so that the file
 * grows block by block the way a program's writes make it grow. */
static uint64_t make_file(struct xfs *fs, const struct xfs_inode *dir, const char *name,
                          uint32_t len, uint32_t chunk) {
    struct xfs_inode ip;
    uint64_t ino;
    uint32_t put;
    must(xfs_create(fs, dir, name, (uint32_t)strlen(name), 0100644, NOW, &ino), name);
    read_inode(fs, ino, &ip);
    for (uint32_t off = 0; off < len; off += chunk) {
        uint32_t n = len - off < chunk ? len - off : chunk;
        must(xfs_file_write(fs, &ip, off, payload + off, n, &put), "a file write");
        read_inode(fs, ino, &ip);
    }
    return ino;
}

/* Enough names to push a directory from shortform through block and leaf
 * format, each of which allocates directory blocks of its own. */
static void fill_directory(struct xfs *fs, uint64_t dirino, uint32_t names) {
    char name[48];
    for (uint32_t i = 0; i < names; i++) {
        struct xfs_inode dir;
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "entry-with-a-long-name-%04u", i);
        (void)make_file(fs, &dir, name, i % 7u == 0 ? 5000u : 0u, 4096u);
    }
}

/* The steps, each one kind of write, so that a damaged image can be traced
 * to the step that damaged it by running that step alone. */
static void step_files(struct xfs *fs) {
    struct xfs_inode root;
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "small", 100u, 100u);
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "large", sizeof payload, 8192u);
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "doomed", 40000u, 4096u);
}

static uint64_t lookup(struct xfs *fs, const char *path) {
    struct xfs_inode ip;
    must(xfs_path_lookup(fs, path, &ip), path);
    return ip.ino;
}

static void step_dir(struct xfs *fs) {
    struct xfs_inode root;
    uint64_t subino;
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "sub", 3u, NOW, &subino), "mkdir");
    fill_directory(fs, subino, 300u);
}

static void step_many(struct xfs *fs) {
    fill_directory(fs, fs->rootino, 200u);
}

static void step_truncate(struct xfs *fs) {
    struct xfs_inode ip;
    read_inode(fs, lookup(fs, "/large"), &ip);
    must(xfs_truncate(fs, &ip, 50000u, NOW), "truncate");
}

static void step_unlink(struct xfs *fs) {
    struct xfs_inode root;
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "doomed", 6u, NOW), "unlink");
}

static void step_attr(struct xfs *fs) {
    struct xfs_inode ip;
    uint8_t big[3000];
    uint64_t ino = lookup(fs, "/small");
    read_inode(fs, ino, &ip);
    must(xfs_attr_set(fs, &ip, "user.short", 10u, (const uint8_t *)"v", 1u, NOW), "attr");
    memset(big, 'x', sizeof big);
    read_inode(fs, ino, &ip);
    must(xfs_attr_set(fs, &ip, "user.big", 8u, big, sizeof big, NOW), "remote attr");
}

static void step_rename(struct xfs *fs) {
    struct xfs_inode root, sub;
    read_inode(fs, fs->rootino, &root);
    read_inode(fs, lookup(fs, "/sub"), &sub);
    must(xfs_rename(fs, &root, "small", 5u, &sub, "moved", 5u, NOW), "rename");
}

static void step_symlink(struct xfs *fs) {
    struct xfs_inode root;
    uint64_t ino;
    read_inode(fs, fs->rootino, &root);
    must(xfs_symlink(fs, &root, "link", 4u, "sub/moved", 9u, NOW, &ino), "symlink");
}

/* Reads a file back whole and compares it with what was written. */
static void must_read_back(struct xfs *fs, uint64_t ino, uint32_t len) {
    static uint8_t got[sizeof payload];
    struct xfs_inode ip;
    uint32_t n = 0;
    read_inode(fs, ino, &ip);
    must(xfs_file_read(fs, &ip, 0, got, len, &n), "reading back");
    if (n != len || memcmp(got, payload, len) != 0) {
        fprintf(stderr, "xfs_writecheck: inode %llu read back wrong\n", (unsigned long long)ino);
        exit(1);
    }
}

/* A file that has an attribute in blocks of its own, then grows: its new
 * data must land where it was written, not past the attribute's blocks.
 * Then removed, which must free the attribute's blocks as well. */
static void step_attrfile(struct xfs *fs) {
    struct xfs_inode root, ip;
    uint8_t big[3000];
    uint32_t put;
    uint64_t ino;
    read_inode(fs, fs->rootino, &root);
    ino = make_file(fs, &root, "attrfile", 4096u, 4096u);
    memset(big, 'y', sizeof big);
    read_inode(fs, ino, &ip);
    must(xfs_attr_set(fs, &ip, "user.big", 8u, big, sizeof big, NOW), "remote attr");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 4096u, payload + 4096u, 20000u, &put), "growing write");
    must_read_back(fs, ino, 24096u);
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "attrfile", 8u, NOW), "unlink with attributes");
}

/* Enough one-block files, each its own owner so no two records merge, to
 * grow the reverse-map tree past one leaf (168 records) into several and a
 * root above them; then most of them removed again, which has to borrow,
 * merge and finally collapse that tree. */
#define STRESS_FILES 1800u
#define STRESS_KEEP  18u /* every eighteenth file survives the drain */

static void stress_name(char *out, size_t room, uint32_t i) {
    snprintf(out, room, "f%05u", i);
}

static void step_fill(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t dirino;
    char name[16];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "stress", 6u, NOW, &dirino), "mkdir stress");
    for (uint32_t i = 0; i < STRESS_FILES; i++) {
        read_inode(fs, dirino, &dir);
        stress_name(name, sizeof name, i);
        (void)make_file(fs, &dir, name, 4096u, 4096u);
    }
}

static void step_drain(struct xfs *fs) {
    struct xfs_inode dir;
    uint64_t dirino = lookup(fs, "/stress");
    char name[16];
    for (uint32_t i = 0; i < STRESS_FILES; i++) {
        if (i % STRESS_KEEP == 0) {
            continue;
        }
        read_inode(fs, dirino, &dir);
        stress_name(name, sizeof name, i);
        must(xfs_unlink(fs, &dir, name, (uint32_t)strlen(name), NOW), "unlink stress");
    }
}

/* Free space cut into a thousand pieces: one-block files side by side, and
 * then every other one removed, so a group holds more separate free extents
 * than one leaf of either free-space tree can (505) — the trees have to
 * split on the way in and merge again as the survivors go. */
#define FRAGMENT_FILES 2400u

/* Removes every other file of the fragment set, from `first`. */
static void unlink_alternate(struct xfs *fs, uint32_t first) {
    struct xfs_inode dir;
    uint64_t dirino = lookup(fs, "/frag");
    char name[16];
    for (uint32_t i = first; i < FRAGMENT_FILES; i += 2u) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "g%05u", i);
        must(xfs_unlink(fs, &dir, name, (uint32_t)strlen(name), NOW), "unlink frag");
    }
}

static void step_fragment(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t dirino;
    char name[16];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "frag", 4u, NOW, &dirino), "mkdir frag");
    for (uint32_t i = 0; i < FRAGMENT_FILES; i++) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "g%05u", i);
        (void)make_file(fs, &dir, name, 4096u, 4096u);
    }
    unlink_alternate(fs, 0);
}

/* The other half, which joins every hole back into a run. */
static void step_defragment(struct xfs *fs) {
    unlink_alternate(fs, 1u);
}

/* A file that has to become a b-tree: written after `fragment`, so each of
 * its blocks lands in a one-block hole and is an extent of its own — far
 * more than the inode holds. Read back whole, cut to a quarter and read
 * again, then a second one written and removed, which must give back both
 * its blocks and its tree's leaves. */
#define BTREE_FILE_BYTES (4u * 1024u * 1024u)


static void step_btreefile(struct xfs *fs) {
    struct xfs_inode root, ip;
    uint64_t ino;
    read_inode(fs, fs->rootino, &root);
    ino = make_file(fs, &root, "fragmented", BTREE_FILE_BYTES, 65536u);
    read_inode(fs, ino, &ip);
    printf("xfs_writecheck: the fragmented file has %u extents, format %u\n", ip.nextents,
           ip.format);
    must_read_back(fs, ino, BTREE_FILE_BYTES);
    must(xfs_truncate(fs, &ip, BTREE_FILE_BYTES / 4u, NOW), "truncate a b-tree file");
    must_read_back(fs, ino, BTREE_FILE_BYTES / 4u);
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "fragmented2", BTREE_FILE_BYTES / 2u, 65536u);
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "fragmented2", 11u, NOW), "unlink a b-tree file");
}

/* A power cut straight after a commit: the transaction is in the log and
 * the unmount record is not, so the next mount finds the log dirty and
 * replays it — from the tail the newest record names, round the ring. The
 * mount here is the kernel's own, so the replay is too; what follows it is
 * `xfs_repair`'s verdict on the result. */
static void step_replay(struct xfs *fs) {
    static struct xfs again;
    struct xfs_inode root;
    read_inode(fs, fs->rootino, &root);
    must(xfs_flush(fs), "a checkpoint before the crash"); /* the replay is this step's alone */
    fs->skip_unmount_record = true;
    (void)make_file(fs, &root, "after-the-crash", 9000u, 4096u);
    must(xfs_flush(fs), "flush before the crash");
    bcache_invalidate(fs->cache);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    if (!xfs_writable(&again)) {
        fprintf(stderr, "xfs_writecheck: the replayed filesystem is not writable\n");
        exit(1);
    }
    must_read_back(&again, lookup(&again, "/after-the-crash"), 9000u);
    *fs = again;
}

/* Logs a size change for `ino` WITHOUT writing it in place, committed or
 * not: after a crash the log is the only place the change exists, so what
 * the next mount does with it is the whole of what is being judged. */
static void log_size_only(struct xfs *fs, uint64_t ino, uint64_t size, bool committed) {
    static uint8_t core[2048];
    struct xfs_log_inode_item item = {.ino = ino, .core = core};
    struct bbuf *b;
    uint64_t block;
    xfs_inode_place(fs, ino, &block, &item.boffset);
    item.chunk_block = block;
    must(bcache_get(fs->cache, block, &b), "reading the inode to log");
    memcpy(core, b->data + item.boffset, fs->inodesize);
    bcache_put(fs->cache, b);
    xfs_put_be64(core + XFS_DI_SIZE, size);
    xfs_reseal(fs, core, fs->inodesize, XFS_DI_CRC);
    fs->skip_commit_record = !committed;
    must(xfs_log_inodes(fs, &item, 1u), "logging the size change");
}

static uint64_t size_of(struct xfs *fs, uint64_t ino) {
    struct xfs_inode ip;
    read_inode(fs, ino, &ip);
    return ip.size;
}

/* Logs a size change (not written in place), crashes, remounts, and
 * returns the file's size as the replayed filesystem sees it. */
static uint64_t crash_after_logging(struct xfs *fs, uint64_t ino, uint64_t size, bool committed) {
    static struct xfs again;
    uint64_t seen;
    must(xfs_flush(fs), "flush before the logging");
    fs->skip_unmount_record = true;
    log_size_only(fs, ino, size, committed);
    must(xfs_flush(fs), "flush before the crash");
    bcache_invalidate(fs->cache);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    seen = size_of(&again, ino);
    *fs = again;
    return seen;
}

/* A crash after a transaction was written to the log but before its
 * COMMIT_TRANS — a record cut off mid-transaction. Replay must leave that
 * change out; the same change committed must be applied, which is the
 * control that shows the first result is the commit's doing. One crash
 * each, so each time the transaction judged is the newest in the log. */
static void step_uncommitted(struct xfs *fs) {
    struct xfs_inode root;
    uint64_t cut, kept, kept_size, cut_size;
    read_inode(fs, fs->rootino, &root);
    cut = make_file(fs, &root, "cut-off", 9000u, 4096u);
    read_inode(fs, fs->rootino, &root);
    kept = make_file(fs, &root, "committed", 9000u, 4096u);
    kept_size = crash_after_logging(fs, kept, 4000u, true);
    cut_size = crash_after_logging(fs, cut, 1u, false);
    if (kept_size != 4000u || cut_size != 9000u) {
        fprintf(stderr, "xfs_writecheck: after replay the committed file is %llu bytes (want 4000), "
                "the cut-off one %llu (want 9000)\n", (unsigned long long)kept_size,
                (unsigned long long)cut_size);
        exit(1);
    }
    must(xfs_log_mark_clean(fs), "closing the log after the last replay");
}

/* A power cut between a commit and the next flush: the log's blocks reach
 * the image (write-ahead puts them first) and nothing else does — every
 * other dirty buffer is forgotten, as a machine that lost power forgets
 * its memory. */
static void crash_keeping_only_the_log(struct xfs *fs) {
    struct bcache *c = fs->cache;
    uint64_t lba = fs->log_base / BS;
    uint64_t count = ((uint64_t)fs->logblocks * fs->blocksize + BS - 1u) / BS;
    /* Operations wait for the log together since 2027-01-01 (xfs_txn.c): what the write-ahead rule puts on
     * the device is the log as it was last made, so it is made first, as a force or a crowded set makes it. */
    must(xfs_txn_flush(fs), "the operations that waited, into the log");
    must(bcache_flush_range(c, lba, count), "writing the log's blocks alone");
    bcache_lose_what_is_dirty(c);
    bcache_invalidate(c);
}

/* Grows file `ino` by 1000 bytes inside the block it already has — a size
 * change, logged by the writer itself — then crashes before any flush and
 * mounts again. `old_close` writes the unmount record straight after the
 * commit first, as close_txn did until 2026-12-13: the control. Returns
 * the size the new mount sees, and whether it found the log dirty. */
static uint64_t crash_before_flush(struct xfs *fs, uint64_t ino, bool old_close, bool *dirty) {
    static struct xfs again;
    struct xfs_inode ip;
    uint32_t put = 0;
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, ip.size, payload, 1000u, &put), "a logged size change");
    must(xfs_txn_flush(fs), "the size change into the log"); /* the commit this step is about */
    if (old_close) {
        must(xfs_log_mark_clean(fs), "the old unmount record straight after the commit");
    }
    crash_keeping_only_the_log(fs);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    must(xfs_writable(&again) ? KERR_OK : KERR_ROFS, "a writable mount after the crash");
    *dirty = again.log_was_dirty && again.log_replayed;
    *fs = again;
    return size_of(fs, ino);
}

/* **A commit leaves the log dirty until the flush.** The change is only in
 * the log when the power goes, so the next mount must find the log dirty,
 * check, replay, and see the new size. The control is the old order — an
 * unmount record after every commit — where the same crash leaves a log
 * that says "clean": nothing is checked or replayed and the change is
 * silently gone (on the board, with metadata half written, that mounted a
 * damaged root read-write). The final flush must leave `xfs_repair -n`
 * nothing to say, a dirty log included. */
static void step_commitcrash(struct xfs *fs) {
    struct xfs_inode root;
    uint64_t ino, old_size, new_size;
    bool old_dirty = true, new_dirty = false;
    read_inode(fs, fs->rootino, &root);
    ino = make_file(fs, &root, "commit-crash", 9000u, 4096u);
    must(xfs_flush(fs), "the file in place before the crashes");
    old_size = crash_before_flush(fs, ino, true, &old_dirty);
    new_size = crash_before_flush(fs, ino, false, &new_dirty);
    printf("xfs_writecheck: commit then crash — old order: log %s, %llu bytes; now: log %s, "
           "%llu bytes\n", old_dirty ? "dirty" : "clean", (unsigned long long)old_size,
           new_dirty ? "dirty, replayed" : "clean", (unsigned long long)new_size);
    if (old_dirty || old_size != 9000u || !new_dirty || new_size != 10000u) {
        fprintf(stderr, "xfs_writecheck: want the old order clean at 9000 bytes and the new "
                "one replayed at 10000\n");
        exit(1);
    }
}

#define BATCH_FILES 40u

/* What `batch_of_operations` leaves of file i: 0 for removed. */
static uint64_t batch_size(uint32_t i) {
    return i % 4u == 0 ? 0u : (i % 4u == 1 ? 1000u : 3000u + i * 700u);
}

/* Forty files made, a quarter of them removed and a quarter cut, with no
 * checkpoint anywhere between. */
static void batch_of_operations(struct xfs *fs) {
    struct xfs_inode root, ip;
    char name[24];
    for (uint32_t i = 0; i < BATCH_FILES; i++) {
        snprintf(name, sizeof name, "batch-%02u", i);
        read_inode(fs, fs->rootino, &root);
        read_inode(fs, make_file(fs, &root, name, 3000u + i * 700u, 4096u), &ip);
        read_inode(fs, fs->rootino, &root);
        if (i % 4u == 0) {
            must(xfs_unlink(fs, &root, name, (uint32_t)strlen(name), NOW), "removing in the batch");
        } else if (i % 4u == 1) {
            must(xfs_truncate(fs, &ip, 1000u, NOW), "cutting in the batch");
        }
    }
}

/* How many files of the batch are not as it left them. */
static uint32_t batch_wrong(struct xfs *fs) {
    char path[32];
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < BATCH_FILES; i++) {
        struct xfs_inode ip;
        int rc;
        snprintf(path, sizeof path, "/batch-%02u", i);
        rc = xfs_path_lookup(fs, path, &ip);
        if ((batch_size(i) == 0) != (rc == KERR_NOENT) || (rc == KERR_OK && ip.size != batch_size(i))) {
            fprintf(stderr, "xfs_writecheck: %s is rc %d, %llu bytes (want %llu)\n", path, rc,
                    rc == KERR_OK ? (unsigned long long)ip.size : 0ull, (unsigned long long)batch_size(i));
            wrong++;
        }
    }
    return wrong;
}

/* **A batch of operations that only the log has, and a power cut** (plans
 * K6.2, K6.3). Each operation is a transaction of the blocks it changed
 * (xfs_txn.c), so the log has all of them though nothing was checkpointed.
 * The mount must find the log dirty, replay it, be writable, and have every
 * file of the batch with its length or gone, as the batch left it; the final
 * flush must leave `xfs_repair -n` nothing to say. Until every operation was
 * a transaction the log held inode records only, and this cut lost every
 * file. What the files hold is not asked: contents are in no log, and these
 * were in the cache when the power went. */
static void step_txnbatch(struct xfs *fs) {
    static struct xfs again;
    uint64_t outside = 0, rolled = 0;
    uint32_t wrong;
    must(xfs_flush(fs), "a checkpoint before the batch");
    batch_of_operations(fs);
    crash_keeping_only_the_log(fs);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    must(xfs_writable(&again) && again.log_was_dirty && again.log_replayed ? KERR_OK : KERR_ROFS,
         "a writable mount that replayed the batch");
    *fs = again;
    wrong = batch_wrong(fs);
    xfs_txn_counts(fs, &outside, &rolled);
    printf("xfs_writecheck: %u files made, removed and cut with no checkpoint, a power cut: %u wrong after "
           "the replay (%llu transactions in parts so far)\n", BATCH_FILES, wrong, (unsigned long long)rolled);
    if (wrong != 0) {
        exit(1);
    }
}

/* **What an fsync promises, with the power cut straight after it** (plan
 * K6.5). A file is grown and another made, each with contents, and nothing
 * is checkpointed: `xfs_force_log` alone, then every dirty block of the
 * cache is lost. After the replay both files have their lengths **and their
 * contents**: the force wrote them too, which is what `txnbatch` above
 * could not ask. */
static void step_fsynccut(struct xfs *fs) {
    static struct xfs again;
    static uint8_t back[20000];
    struct xfs_inode root, ip;
    uint64_t grown, made;
    uint32_t got = 0;
    read_inode(fs, fs->rootino, &root);
    grown = make_file(fs, &root, "synced-grown", 5000u, 4096u);
    must(xfs_flush(fs), "a checkpoint before the fsync");
    read_inode(fs, grown, &ip);
    must(xfs_file_write(fs, &ip, 5000u, payload + 5000u, 15000u, &got), "growing the file");
    read_inode(fs, fs->rootino, &root);
    made = make_file(fs, &root, "synced-made", 9000u, 4096u);
    must(xfs_force_log(fs), "forcing the log");
    bcache_lose_what_is_dirty(fs->cache);
    bcache_invalidate(fs->cache);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    must(xfs_writable(&again) && again.log_was_dirty && again.log_replayed ? KERR_OK : KERR_ROFS,
         "a writable mount that replayed the log");
    *fs = again;
    read_inode(fs, grown, &ip);
    must(ip.size == 20000u ? KERR_OK : KERR_IO, "the grown file's length");
    must(xfs_file_read(fs, &ip, 0, back, 20000u, &got), "reading the grown file");
    must(got == 20000u && memcmp(back, payload, 20000u) == 0 ? KERR_OK : KERR_IO, "the grown file's contents");
    read_inode(fs, made, &ip);
    must(xfs_file_read(fs, &ip, 0, back, 9000u, &got), "reading the made file");
    must(ip.size == 9000u && got == 9000u && memcmp(back, payload, 9000u) == 0 ? KERR_OK : KERR_IO,
         "the made file's length and contents");
    printf("xfs_writecheck: two files written, the log forced, a power cut: both whole after the replay\n");
}

/* **A transaction cut off before its commit is not applied, though one
 * before it committed.** Two files are made; the second one's transaction
 * is written without its commit record, as a power cut in the middle of
 * writing it leaves it. After the replay the first is there and the second
 * is not, and nothing of the second is anywhere. (With one id for every
 * transaction, as until 2026-12-24, the replay took the cut one for
 * committed, because the first was.) */
static void step_txncut(struct xfs *fs) {
    static struct xfs again;
    struct xfs_inode root, ip;
    must(xfs_flush(fs), "a checkpoint before the two");
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "cut-whole", 0u, 4096u);
    must(xfs_txn_flush(fs), "the first file's transaction, whole"); /* or the two would be one transaction */
    read_inode(fs, fs->rootino, &root);
    fs->skip_commit_record = true;
    (void)make_file(fs, &root, "cut-short", 0u, 4096u);
    crash_keeping_only_the_log(fs);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    must(xfs_writable(&again) ? KERR_OK : KERR_ROFS, "a writable mount after the cut transaction");
    *fs = again;
    if (xfs_path_lookup(fs, "/cut-whole", &ip) != KERR_OK || xfs_path_lookup(fs, "/cut-short", &ip) != KERR_NOENT) {
        fprintf(stderr, "xfs_writecheck: want the committed file there and the cut one not\n");
        exit(1);
    }
    printf("xfs_writecheck: a transaction cut before its commit was not applied\n");
}

/* Holds the unmount record back from every later checkpoint, the final
 * flush included: the image is left as a power cut straight after a flush
 * leaves it. For the script's control, which shows that `xfs_repair -n`
 * does fail on a log left dirty — so its silence after every other run
 * means the log was clean. Only when asked for (`XFS_WRITECHECK_LEAVEDIRTY`),
 * so a run of every step still ends clean. */
static void step_leavedirty(struct xfs *fs) {
    fs->skip_unmount_record = getenv("XFS_WRITECHECK_LEAVEDIRTY") != NULL;
}

/* Appends to one file a byte at a time — each a logged size change — until
 * the log's head has gone round the ring and some way past, so that records
 * were written across its end and the cycle moved on. `mkfs.xfs` will not
 * make a log under 64 MiB, so going round it takes tens of thousands of
 * these; a host run does them in seconds. The replay step after it then has
 * to find its tail behind the wrap. */
#define WRAP_PAST 200u /* records past the wrap, so the head is well clear of it */

static void step_wrap(struct xfs *fs) {
    struct xfs_inode root, ip;
    uint32_t start = fs->log_cycle, past = 0, put;
    uint64_t ino;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "ring", 4u, 0100644, NOW, &ino), "ring");
    read_inode(fs, ino, &ip);
    xfs_log_each_operation(true); /* a record a write: waiting together, they would take hours to go round */
    for (uint32_t i = 0; past < WRAP_PAST; i++) {
        must(xfs_file_write(fs, &ip, i, payload + (i % sizeof payload), 1u, &put), "ring write");
        past += fs->log_cycle != start ? 1u : 0u;
    }
    xfs_log_each_operation(false);
}

/* Reads back the board fixtures' files — `/p1` to `/pN`, each the 64 KiB
 * payload of bytes `i % 256` (test/hil/fixtures.py) — for an image made the
 * way the suite makes them. Reads only; a step for finding read bugs on the
 * host instead of on the board. */
static void step_fixture(struct xfs *fs) {
    static uint8_t got[65536];
    char path[16];
    for (uint32_t i = 1;; i++) {
        struct xfs_inode ip;
        uint32_t n = 0;
        snprintf(path, sizeof path, "/p%u", i);
        if (xfs_path_lookup(fs, path, &ip) != KERR_OK) {
            printf("xfs_writecheck: %u fixture files read back\n", i - 1u);
            return;
        }
        must(xfs_file_read(fs, &ip, 0, got, sizeof got, &n), path);
        for (uint32_t j = 0; j < n; j++) {
            if (got[j] != (uint8_t)j) {
                fprintf(stderr, "xfs_writecheck: %s differs at byte %u\n", path, j);
                exit(1);
            }
        }
    }
}

/* Removes every `/p<N>` an image was made with. `mkfs.xfs -p` fills its
 * chunks as Linux does, and a full chunk has **no** free-inode record — so
 * freeing an inode in one has to put a record back, which was refused
 * until the inode trees were whole B+trees. */
static void step_unlinkproto(struct xfs *fs) {
    char name[16];
    uint32_t removed = 0;
    for (uint32_t i = 1;; i++) {
        struct xfs_inode root;
        int rc;
        snprintf(name, sizeof name, "p%u", i);
        read_inode(fs, fs->rootino, &root);
        rc = xfs_unlink(fs, &root, name, (uint32_t)strlen(name), NOW);
        if (rc == KERR_NOENT) {
            break;
        }
        must(rc, "unlink a file mkfs made");
        removed++;
    }
    printf("xfs_writecheck: %u files mkfs made were removed\n", removed);
}

/* Enough inodes in one group to grow the inode tree past a leaf (252
 * chunks of 64), and then all of them removed again. */
#define MANY_INODES 17000u

static void step_inodes(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t dirino, ino;
    char name[16];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "ino", 3u, NOW, &dirino), "mkdir ino");
    for (uint32_t i = 0; i < MANY_INODES; i++) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "i%05u", i);
        must(xfs_create(fs, &dir, name, (uint32_t)strlen(name), 0100644, NOW, &ino), name);
    }
    printf("xfs_writecheck: %u inodes made\n", MANY_INODES);
}

static void step_noinodes(struct xfs *fs) {
    struct xfs_inode dir;
    uint64_t dirino = lookup(fs, "/ino");
    char name[16];
    for (uint32_t i = 0; i < MANY_INODES; i++) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "i%05u", i);
        must(xfs_unlink(fs, &dir, name, (uint32_t)strlen(name), NOW), "unlink ino");
    }
}

/* Compares part of a file with `want`. */
static void must_match(struct xfs *fs, uint64_t ino, uint64_t off, const uint8_t *want,
                       uint32_t len, const char *what) {
    static uint8_t got[1u << 20];
    struct xfs_inode ip;
    uint32_t n = 0;
    read_inode(fs, ino, &ip);
    must(xfs_file_read(fs, &ip, off, got, len, &n), what);
    if (n != len || memcmp(got, want, len) != 0) {
        fprintf(stderr, "xfs_writecheck: %s reads back wrong\n", what);
        exit(1);
    }
}

/* A reflink copy: a file made to share every block of another, as
 * `cp --reflink` makes one — and `xfs_repair` has to accept that structure
 * before anything is done to it. Then a write into the copy, which must
 * leave the original as it was; the copy cut short; the original removed,
 * which must leave the copy whole. */
#define REFLINK_BYTES 200000u

static void step_reflink(struct xfs *fs) {
    static const uint8_t patch[16] = "COPY-ON-WRITE!!";
    struct xfs_inode root, a, b;
    uint64_t orig, copy;
    uint32_t put;
    if (!fs->has_reflink) {
        return; /* a filesystem made without reflink has nothing to share with */
    }
    read_inode(fs, fs->rootino, &root);
    orig = make_file(fs, &root, "orig", REFLINK_BYTES, 65536u);
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "copy", 4u, 0100644, NOW, &copy), "create copy");
    read_inode(fs, orig, &a);
    read_inode(fs, copy, &b);
    must(xfs_reflink_clone(fs, &a, &b), "reflink clone");
    must_read_back(fs, copy, REFLINK_BYTES);
    read_inode(fs, copy, &b);
    must(xfs_file_write(fs, &b, 50000u, patch, sizeof patch, &put), "write into the copy");
    must_match(fs, copy, 50000u, patch, sizeof patch, "the written copy");
    must_read_back(fs, orig, REFLINK_BYTES); /* the original did not change */
    read_inode(fs, copy, &b);
    must(xfs_truncate(fs, &b, 120000u, NOW), "truncate the copy");
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "orig", 4u, NOW), "unlink the original");
    must_match(fs, copy, 0, payload, 50000u, "the copy's head");
    must_match(fs, copy, 50016u, payload + 50016u, 120000u - 50016u, "the copy's tail");
}

/* Holes: a write a megabyte past the end, one into the hole it left, and a
 * file made longer by truncate then written in the middle of the gap. */
static void step_holes(struct xfs *fs) {
    static uint8_t zeroes[300000];
    struct xfs_inode root, ip;
    uint64_t ino;
    uint32_t put;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "sparse", 6u, 0100644, NOW, &ino), "create sparse");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 1000000u, payload, 100u, &put), "write past the end");
    must_match(fs, ino, 0, zeroes, sizeof zeroes, "the hole before it");
    must_match(fs, ino, 1000000u, payload, 100u, "the write past the end");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 300000u, payload, 9000u, &put), "write into the hole");
    must_match(fs, ino, 300000u, payload, 9000u, "the filled hole");
    must_match(fs, ino, 309000u, zeroes, 4000u, "the rest of the hole");
    read_inode(fs, ino, &ip);
    must(xfs_truncate(fs, &ip, 3000000u, NOW), "truncate upward");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 2500000u, payload, 5000u, &put), "write into the new hole");
    must_match(fs, ino, 2500000u, payload, 5000u, "the write into the new hole");
}

/* The board self-test's directory growth, name for name: `g` and two bytes
 * from `'0' + i / 10` and `'0' + i % 10`, which run past `'9'` into
 * punctuation and bytes above 0x7f, twelve hundred of them in the root,
 * added, found and removed, twice. */
static void boardgrow_name(char *name, uint32_t i) {
    name[0] = 'g';
    name[1] = (char)('0' + i / 10u);
    name[2] = (char)('0' + i % 10u);
    name[3] = '\0';
}

static void step_boardgrow(struct xfs *fs) {
    char name[4];
    uint64_t ino;
    for (uint32_t pass = 0; pass < 2u; pass++) {
        for (uint32_t i = 0; i < 1200u; i++) {
            struct xfs_inode root;
            read_inode(fs, fs->rootino, &root);
            boardgrow_name(name, i);
            must(xfs_create(fs, &root, name, 3u, 0100644, NOW, &ino), "boardgrow create");
        }
        for (uint32_t i = 0; i < 1200u; i++) {
            struct xfs_inode root;
            read_inode(fs, fs->rootino, &root);
            boardgrow_name(name, i);
            if (xfs_dir_lookup(fs, &root, name, 3u, &ino) != KERR_OK) {
                fprintf(stderr, "boardgrow: pass %u: name %u not found\n", pass, i);
                exit(1);
            }
        }
        for (uint32_t i = 0; i < 1200u; i++) {
            struct xfs_inode root;
            int rc;
            read_inode(fs, fs->rootino, &root);
            boardgrow_name(name, i);
            rc = xfs_unlink(fs, &root, name, 3u, NOW);
            if (rc != KERR_OK) {
                fprintf(stderr, "boardgrow: pass %u: unlink of name %u failed: %d\n", pass, i, rc);
                (void)xfs_flush(fs); /* left as it was, for xfs_db */
                exit(1);
            }
        }
    }
}


/* How many 3-character names a new directory holds before it leaves its
 * inode (shortform to block). */
static uint32_t shortform_capacity(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t dirino, ino;
    char name[16];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "measure", 7u, NOW, &dirino), "renamegrow mkdir");
    for (uint32_t i = 0;; i++) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "f%02u", i);
        must(xfs_create(fs, &dir, name, 3u, 0100644, NOW, &ino), "renamegrow measure");
        read_inode(fs, dirino, &dir);
        if (dir.format != XFS_DINODE_FMT_LOCAL) {
            return i; /* i names fitted; the (i+1)th did not */
        }
    }
}

/* A rename within one directory whose new, longer name makes the directory
 * leave its inode. The remove after the add read the directory as it was
 * *before* the add — a shortform directory that no longer existed — found
 * no old name and failed ENOENT, leaving both names on one link: the
 * board's `/bin/sh` → `/bin/sh.prev-20261215b` (2026-12-15). */
static void step_renamegrow(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t dirino, ino, found;
    char name[16];
    uint32_t fit = shortform_capacity(fs);
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "grow", 4u, NOW, &dirino), "renamegrow mkdir");
    for (uint32_t i = 0; i < fit; i++) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "f%02u", i);
        must(xfs_create(fs, &dir, name, 3u, 0100644, NOW, &ino), "renamegrow fill");
    }
    read_inode(fs, dirino, &dir);
    if (dir.format != XFS_DINODE_FMT_LOCAL) {
        fprintf(stderr, "renamegrow: the directory left its inode before the rename\n");
        exit(1);
    }
    must(xfs_rename(fs, &dir, "f00", 3u, &dir, "f00-renamed-to-a-much-longer-name", 33u, NOW),
         "renamegrow rename");
    read_inode(fs, dirino, &dir);
    if (dir.format == XFS_DINODE_FMT_LOCAL) {
        fprintf(stderr, "renamegrow: the rename did not grow the directory: no test\n");
        exit(1);
    }
    if (xfs_dir_lookup(fs, &dir, "f00", 3u, &found) == KERR_OK ||
        xfs_dir_lookup(fs, &dir, "f00-renamed-to-a-much-longer-name", 33u, &found) != KERR_OK) {
        fprintf(stderr, "renamegrow: the names are wrong after the rename\n");
        exit(1);
    }
}

/* A rename onto an existing name whose file has a second link, in a
 * directory of `fill` other names (0: shortform; many: block): the board's
 * `sh.next` -> `sh` while `sh.prev` also names the old shell. */
static void rename_replace_in(struct xfs *fs, const char *dirname, uint32_t fill) {
    struct xfs_inode root, dir;
    uint64_t dirino, oldino, newino, found;
    char name[32];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, dirname, (uint32_t)strlen(dirname), NOW, &dirino), "renamereplace mkdir");
    for (uint32_t i = 0; i < fill; i++) {
        read_inode(fs, dirino, &dir);
        snprintf(name, sizeof name, "filler-name-%04u", i);
        must(xfs_create(fs, &dir, name, (uint32_t)strlen(name), 0100644, NOW, &found), "renamereplace fill");
    }
    read_inode(fs, dirino, &dir);
    must(xfs_create(fs, &dir, "sh", 2u, 0100755, NOW, &oldino), "renamereplace sh");
    read_inode(fs, dirino, &dir);
    must(xfs_link(fs, &dir, "sh.prev-20261215b", 17u, oldino, NOW), "renamereplace link");
    read_inode(fs, dirino, &dir);
    must(xfs_create(fs, &dir, "sh.next", 7u, 0100755, NOW, &newino), "renamereplace sh.next");
    read_inode(fs, dirino, &dir);
    must(xfs_rename(fs, &dir, "sh.next", 7u, &dir, "sh", 2u, NOW), "renamereplace rename");
    read_inode(fs, dirino, &dir);
    if (xfs_dir_lookup(fs, &dir, "sh", 2u, &found) != KERR_OK || found != newino ||
        xfs_dir_lookup(fs, &dir, "sh.next", 7u, &found) == KERR_OK ||
        xfs_dir_lookup(fs, &dir, "sh.prev-20261215b", 17u, &found) != KERR_OK || found != oldino) {
        fprintf(stderr, "renamereplace: %s: the names are wrong after the rename\n", dirname);
        exit(1);
    }
}

static void step_renamereplace(struct xfs *fs) {
    rename_replace_in(fs, "rr-short", 0u);
    rename_replace_in(fs, "rr-block", 40u);
    rename_replace_in(fs, "rr-leaf", 400u);
}
/* Adds up a group's free blocks, as the trim's own walker sees them. */
static int count_free(void *self, uint32_t agno, uint32_t start, uint32_t count) {
    (void)agno;
    (void)start;
    *(uint64_t *)self += count;
    return KERR_OK;
}

static uint64_t free_blocks(struct xfs *fs) {
    uint64_t n = 0;
    for (uint32_t agno = 0; agno < fs->agcount; agno++) {
        must(xfs_free_extents_each(fs, agno, count_free, &n), "walk the free extents");
    }
    return n;
}

/* A file kept and a megabyte written and removed: free space the
 * filesystem once used. Returns the kept file's inode. */
static uint64_t trim_setup(struct xfs *fs) {
    struct xfs_inode root, ip;
    uint64_t keep, gone;
    uint32_t put;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "trimkeep", 8u, 0100644, NOW, &keep), "create trimkeep");
    read_inode(fs, keep, &ip);
    must(xfs_file_write(fs, &ip, 0, payload, 300000u, &put), "write trimkeep");
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "trimgone", 8u, 0100644, NOW, &gone), "create trimgone");
    read_inode(fs, gone, &ip);
    must(xfs_file_write(fs, &ip, 0, payload, 1000000u, &put), "write trimgone");
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "trimgone", 8u, NOW), "unlink trimgone");
    return keep;
}

/* Everything free discarded, and nothing else: the walker's count, the
 * trim's and the device's agree. */
static void trim_everything(struct xfs *fs) {
    struct xfs_trim_range all = {.start = 0, .len = fs->dblocks, .minlen = 1};
    uint64_t trimmed = 0;
    must(xfs_trim(fs, &all, &trimmed), "trim");
    if (trimmed == 0 || trimmed != free_blocks(fs) || trimmed != discarded_blocks) {
        fprintf(stderr, "trim: %llu trimmed, %llu free, %llu discarded\n",
                (unsigned long long)trimmed, (unsigned long long)free_blocks(fs),
                (unsigned long long)discarded_blocks);
        exit(1);
    }
}

/* A minimum longer than any free extent trims nothing; a range past the
 * end is refused. */
static void trim_limits(struct xfs *fs) {
    struct xfs_trim_range none = {.start = 0, .len = fs->dblocks, .minlen = fs->dblocks};
    struct xfs_trim_range past = {.start = fs->dblocks, .len = 1, .minlen = 1};
    uint64_t trimmed = 0;
    must(xfs_trim(fs, &none, &trimmed), "trim with a long minimum");
    if (trimmed != 0 || xfs_trim(fs, &past, &trimmed) != KERR_INVAL) {
        fprintf(stderr, "trim: a long minimum trimmed %llu, or a range past the end ran\n",
                (unsigned long long)trimmed);
        exit(1);
    }
}

/* A file written over trimmed blocks, with part of one block left
 * unwritten between two writes: zeroes there, not the poison. */
static void write_over_trimmed(struct xfs *fs) {
    static const uint8_t zeroes[4000];
    struct xfs_inode root, ip;
    uint64_t ino;
    uint32_t put;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "trimnew", 7u, 0100644, NOW, &ino), "create trimnew");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 0, payload, 5000u, &put), "write trimnew");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 9000u, payload, 5000u, &put), "write trimnew past a gap");
    must_match(fs, ino, 5000u, zeroes, sizeof zeroes, "the gap over trimmed blocks");
    must_match(fs, ino, 9000u, payload, 5000u, "the write past the gap");
}

/* Trim, as `fstrim` asks for it: every free block discarded and nothing
 * else. The kept file is read back from the device (the cache forgotten),
 * the limits are honoured, and a file written afterwards over trimmed
 * blocks reads zeroes where it was not written. Then `xfs_repair` judges
 * every tree. */
static void step_trim(struct xfs *fs) {
    uint64_t keep = trim_setup(fs);
    trim_everything(fs);
    bcache_invalidate(fs->cache);
    must_match(fs, keep, 0, payload, 300000u, "the kept file after the trim");
    trim_limits(fs);
    write_over_trimmed(fs);
}

/* What lies past the end of a file is not the file's: a truncate into the
 * middle of a block, then a write further on, must read zeroes in between,
 * not the bytes the truncate cut off. */
static void step_eofzero(struct xfs *fs) {
    static const uint8_t zeroes[4000];
    struct xfs_inode root, ip;
    uint64_t ino;
    uint32_t put;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "eofzero", 7u, 0100644, NOW, &ino), "create eofzero");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 0, payload, 12000u, &put), "write eofzero");
    read_inode(fs, ino, &ip);
    must(xfs_truncate(fs, &ip, 5000u, NOW), "truncate into a block");
    read_inode(fs, ino, &ip);
    must(xfs_file_write(fs, &ip, 9000u, payload, 100u, &put), "write past the cut");
    must_match(fs, ino, 0, payload, 5000u, "what the truncate kept");
    must_match(fs, ino, 5000u, zeroes, sizeof zeroes, "what the truncate cut off");
}

struct step {
    const char *name;
    void (*run)(struct xfs *fs);
};

/* Marks an empty file realtime, as `chattr +r` does: the flag is only ever
 * set on a file with no blocks, since its blocks would then be on the wrong
 * device. */
static void make_realtime(struct xfs *fs, uint64_t ino) {
    uint64_t block;
    uint32_t boffset;
    struct bbuf *b;
    uint8_t *di;
    xfs_inode_place(fs, ino, &block, &boffset);
    must(bcache_get(fs->cache, block, &b), "reading the inode to mark it realtime");
    di = b->data + boffset;
    xfs_put_be16(di + XFS_DI_FLAGS, (uint16_t)(xfs_be16(di + XFS_DI_FLAGS) | XFS_DIFLAG_REALTIME));
    xfs_reseal(fs, di, fs->inodesize, XFS_DI_CRC);
    bcache_dirty(b);
    bcache_put(fs->cache, b);
}

static uint64_t realtime_file(struct xfs *fs, struct xfs_inode *root, const char *name) {
    uint64_t ino;
    must(xfs_create(fs, root, name, (uint32_t)strlen(name), 0100644, NOW, &ino), "create realtime");
    make_realtime(fs, ino);
    return ino;
}

/* Realtime files, which only a filesystem with a realtime device has (run
 * with XFS_WRITECHECK_RT): grown block by block, written past the end and
 * into the hole left, truncated, and one removed — so the bitmap, the
 * summary and `sb_frextents` all change and `xfs_repair -n` judges them. */
static void step_realtime(struct xfs *fs) {
    static uint8_t zeroes[65536];
    struct xfs_inode root, ip;
    uint64_t keep, gone;
    uint32_t put;
    if (fs->rt_cache == NULL) {
        return; /* no realtime device given: nothing to judge */
    }
    read_inode(fs, fs->rootino, &root);
    keep = realtime_file(fs, &root, "rtkeep");
    read_inode(fs, keep, &ip);
    for (uint32_t i = 0; i < 5u; i++) {
        must(xfs_file_write(fs, &ip, (uint64_t)i * 3000u, payload + i * 3000u, 3000u, &put),
             "realtime append");
        read_inode(fs, keep, &ip);
    }
    must(xfs_file_write(fs, &ip, 200000u, payload, 5000u, &put), "realtime write past the end");
    read_inode(fs, keep, &ip);
    must(xfs_file_write(fs, &ip, 90000u, payload, 9000u, &put), "realtime write into the hole");
    must_match(fs, keep, 0, payload, 15000u, "the realtime appends");
    must_match(fs, keep, 90000u, payload, 9000u, "the filled realtime hole");
    must_match(fs, keep, 30000u, zeroes, 60000u, "the realtime hole before it");
    read_inode(fs, keep, &ip);
    must(xfs_truncate(fs, &ip, 100000u, NOW), "realtime truncate");
    read_inode(fs, fs->rootino, &root);
    gone = realtime_file(fs, &root, "rtgone");
    read_inode(fs, gone, &ip);
    must(xfs_file_write(fs, &ip, 0, payload, 70000u, &put), "realtime file to remove");
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "rtgone", 6u, NOW), "realtime unlink");
}

/* A file of more extents than a root and one level of leaves can name —
 * 20 x 251 with 512-byte v5 inodes, 25 x 254 with 512-byte v4 ones — so
 * its map needs a level of nodes between them. Every other block is
 * written, which makes each block an extent of its own wherever the
 * allocator puts it. */
#define TALL_EXTENTS 7000u

/* Block `i` of the tall file holds payload block `i % 1024`. */
static const uint8_t *tall_block(uint32_t i) {
    return payload + (size_t)(i % 1024u) * BS;
}

/* The tall file's written blocks read back, and the holes between them as
 * zeroes, for the first `extents` of them. */
static void must_read_tall(struct xfs *fs, uint64_t ino, uint32_t extents) {
    static uint8_t got[2u * BS], zero[BS];
    struct xfs_inode ip;
    read_inode(fs, ino, &ip);
    for (uint32_t i = 0; i < extents; i++) {
        uint32_t n = 0;
        must(xfs_file_read(fs, &ip, (uint64_t)i * 2u * BS, got, 2u * BS, &n), "tall read");
        if (memcmp(got, tall_block(i), BS) != 0 ||
            (n == 2u * BS && memcmp(got + BS, zero, BS) != 0)) {
            fprintf(stderr, "xfs_writecheck: tall file extent %u read back wrong\n", i);
            exit(1);
        }
    }
}

/* The root's level in the inode: 1 for leaves under it, 2 for nodes. */
static uint32_t tall_root_level(struct xfs *fs, uint64_t ino) {
    struct xfs_inode ip;
    read_inode(fs, ino, &ip);
    return ip.format == XFS_DINODE_FMT_BTREE ? (uint32_t)ip.fork[0] << 8 | ip.fork[1] : 0;
}

/* The root level the tall file needs: 2 when its extents are more than the
 * inode's root and one level of leaves name (512-byte inodes), 1 when a
 * larger inode's root names enough leaves. */
static uint32_t tall_levels_needed(const struct xfs *fs) {
    uint32_t root = (fs->inodesize - fs->dinode_size - XFS_BMDR_HDR_BYTES) /
                    (XFS_BMBT_KEY_BYTES + XFS_BMBT_PTR_BYTES);
    uint32_t leaf = (fs->blocksize - xfs_bmbt_hdr(fs)) / XFS_EXTENT_BYTES;
    return TALL_EXTENTS > root * leaf ? 2u : 1u;
}

/* Truncates the tall file to its first `extents` extents and checks them. */
static void cut_tall(struct xfs *fs, uint64_t ino, uint32_t extents) {
    struct xfs_inode ip;
    read_inode(fs, ino, &ip);
    must(xfs_truncate(fs, &ip, (uint64_t)extents * 2u * BS - BS, NOW), "truncate the tall file");
    must_read_tall(fs, ino, extents);
    printf("xfs_writecheck: tall file cut to %u extents, root level %u\n", extents,
           tall_root_level(fs, ino));
}

/* Grows the tall file to three levels, reads it, cuts it back through two
 * levels to extents in the inode, and removes it. */
static void step_tallfork(struct xfs *fs) {
    struct xfs_inode root, ip;
    uint64_t ino;
    uint32_t put;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "tall", 4u, 0100644, NOW, &ino), "create tall");
    for (uint32_t i = 0; i < TALL_EXTENTS; i++) {
        read_inode(fs, ino, &ip);
        must(xfs_file_write(fs, &ip, (uint64_t)i * 2u * BS, tall_block(i), BS, &put), "tall write");
    }
    read_inode(fs, ino, &ip);
    printf("xfs_writecheck: tall file has %u extents, root level %u\n", ip.nextents,
           tall_root_level(fs, ino));
    if (ip.nextents != TALL_EXTENTS || tall_root_level(fs, ino) != tall_levels_needed(fs)) {
        fprintf(stderr, "xfs_writecheck: the tall file's root is at level %u, want %u\n",
                tall_root_level(fs, ino), tall_levels_needed(fs));
        exit(1);
    }
    must_read_tall(fs, ino, TALL_EXTENTS);
    cut_tall(fs, ino, 900u);
    cut_tall(fs, ino, 5u);
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "tall", 4u, NOW), "unlink tall");
}

/* A file with more attributes than one leaf block holds: 1,500 names with
 * 40-byte values (about thirty leaves, so the fork becomes node format and
 * its leaves split), every tenth with a 3,000-byte value in blocks of its
 * own. A block is appended to a second file after each set, so the
 * fork's blocks are never neighbours and its extent map outgrows the inode
 * and becomes a b-tree. All are read back and listed; every other one is
 * removed and both halves checked; then the rest, which empties the leaves
 * and gives every remote value's blocks back. */
#define MANY_ATTRS 1500u

static void attr_name(char *out, size_t room, uint32_t i) {
    snprintf(out, room, "user.attribute-number-%05u", i);
}

/* Attribute `i`'s value: 40 bytes, or 3,000 for every tenth. */
static uint32_t attr_value(uint32_t i, uint8_t *out) {
    uint32_t len = i % 10u == 0 ? 3000u : 40u;
    for (uint32_t k = 0; k < len; k++) {
        out[k] = (uint8_t)(i * 13u + k);
    }
    return len;
}

/* Attribute `i` of `ino` is there with its value, or is not, as wanted. */
static void attr_expect(struct xfs *fs, uint64_t ino, uint32_t i, bool present) {
    static uint8_t want[3000], got[3000];
    struct xfs_inode ip;
    char name[48];
    uint32_t len = attr_value(i, want), vlen = 0;
    int rc;
    attr_name(name, sizeof name, i);
    read_inode(fs, ino, &ip);
    rc = xfs_attr_get(fs, &ip, name, (uint32_t)strlen(name), got, sizeof got, &vlen);
    if (present ? rc != KERR_OK || vlen != len || memcmp(got, want, len) != 0
                : rc != KERR_NOENT) {
        fprintf(stderr, "xfs_writecheck: %s: rc %d, %u bytes (want %s)\n", name, rc, vlen,
                present ? "its value" : "gone");
        exit(1);
    }
}

static int count_attr(void *self, const uint8_t *name, uint32_t namelen, uint8_t flags,
                      uint32_t valuelen) {
    (void)name;
    (void)namelen;
    (void)flags;
    (void)valuelen;
    (*(uint32_t *)self)++;
    return KERR_OK;
}

static uint32_t attr_count(struct xfs *fs, uint64_t ino) {
    struct xfs_inode ip;
    uint32_t n = 0;
    read_inode(fs, ino, &ip);
    must(xfs_attr_list(fs, &ip, count_attr, &n), "list attributes");
    return n;
}

static void attrs_remove(struct xfs *fs, uint64_t ino, uint32_t first, uint32_t step) {
    char name[48];
    for (uint32_t i = first; i < MANY_ATTRS; i += step) {
        struct xfs_inode ip;
        read_inode(fs, ino, &ip);
        attr_name(name, sizeof name, i);
        must(xfs_attr_remove(fs, &ip, name, (uint32_t)strlen(name), NOW), "remove attribute");
    }
}

/* Whether block 0 of the attribute fork is a node (rather than a leaf). */
static bool attr_root_is_node(struct xfs *fs, uint64_t ino) {
    struct xfs_inode ip;
    struct xfs_extent e;
    struct bbuf *b;
    bool node;
    read_inode(fs, ino, &ip);
    must(xfs_attr_bmap(fs, &ip, 0, &e), "attribute block 0");
    must(bcache_get(fs->cache, xfs_fsb_to_block(fs, e.startblock), &b), "attribute block 0");
    node = xfs_be16(b->data + XFS_DA3_MAGIC_OFF) == xfs_magic_for(fs, XFS_BLK_DA_NODE);
    bcache_put(fs->cache, b);
    return node;
}

/* Sets every attribute, appending a block to `spacer` after each. */
static void attrs_set(struct xfs *fs, uint64_t ino, uint64_t spacer) {
    static uint8_t value[3000];
    char name[48];
    uint32_t put = 0;
    for (uint32_t i = 0; i < MANY_ATTRS; i++) {
        struct xfs_inode ip;
        uint32_t len = attr_value(i, value);
        read_inode(fs, ino, &ip);
        attr_name(name, sizeof name, i);
        must(xfs_attr_set(fs, &ip, name, (uint32_t)strlen(name), value, len, NOW), name);
        read_inode(fs, spacer, &ip);
        must(xfs_file_write(fs, &ip, (uint64_t)i * BS, payload, BS, &put), "spacer");
    }
}

/* A file named `name` with every attribute set, checked: a node-format
 * fork whose extent map is a b-tree, all listed, a sample read back. */
static uint64_t many_attrs_file(struct xfs *fs, const char *name, uint64_t spacer) {
    struct xfs_inode root, ip;
    uint64_t ino;
    read_inode(fs, fs->rootino, &root);
    ino = make_file(fs, &root, name, 4096u, 4096u);
    attrs_set(fs, ino, spacer);
    read_inode(fs, ino, &ip);
    printf("xfs_writecheck: %s: %u attributes, fork format %u, %u listed, root %s\n", name,
           MANY_ATTRS, ip.aformat, attr_count(fs, ino),
           attr_root_is_node(fs, ino) ? "a node" : "a leaf");
    if (ip.aformat != XFS_DINODE_FMT_BTREE || attr_count(fs, ino) != MANY_ATTRS ||
        !attr_root_is_node(fs, ino)) {
        fprintf(stderr, "xfs_writecheck: not a node-format fork in a b-tree, of all of them\n");
        exit(1);
    }
    for (uint32_t i = 0; i < MANY_ATTRS; i += 7u) {
        attr_expect(fs, ino, i, true);
    }
    return ino;
}

/* `kept` keeps half its attributes, for `xfs_repair` to judge a populated
 * node fork; `emptied` loses all of them, every leaf and remote value. */
static void step_manyattrs(struct xfs *fs) {
    struct xfs_inode root;
    uint64_t kept, emptied, spacer;
    read_inode(fs, fs->rootino, &root);
    must(xfs_create(fs, &root, "spacer", 6u, 0100644, NOW, &spacer), "create spacer");
    kept = many_attrs_file(fs, "attrs-kept", spacer);
    attrs_remove(fs, kept, 0, 2u);
    for (uint32_t i = 0; i < MANY_ATTRS; i += 7u) {
        attr_expect(fs, kept, i, i % 2u == 1u);
    }
    emptied = many_attrs_file(fs, "attrs-emptied", spacer);
    attrs_remove(fs, emptied, 0, 1u);
    printf("xfs_writecheck: %u attributes kept, %u left on the emptied file\n",
           attr_count(fs, kept), attr_count(fs, emptied));
    must_read_back(fs, emptied, 4096u);
}

/* Extent-free intents in a log a crash left dirty. An extent is taken from
 * free space and an intent to free it logged with no done item — the shape
 * of a crash between Linux logging a free and finishing it — and the
 * remount's replay must free it. Then an extent is taken and freed, and an
 * intent *with* its done item logged: the replay must not free it again.
 * The items are laid out as Linux lays them out (`xfs_logprint` reads them
 * as EFI/EFD), and the free-block count is the judge, with `xfs_repair`. */
static void put_le(uint8_t *p, uint64_t v, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        p[i] = (uint8_t)(v >> (8u * i));
    }
}

/* An EFI or an EFD for one extent: the two formats are the same shape. */
static void free_intent(uint8_t out[32], uint16_t type, uint64_t id, uint64_t fsb,
                        uint32_t len) {
    memset(out, 0, 32);
    put_le(out, type, 2);
    put_le(out + 2, 1, 2);
    put_le(out + 4, 1, 4);
    put_le(out + 8, id, 8);
    put_le(out + 16, fsb, 8);
    put_le(out + 24, len, 4);
}

/* Free space as `xfs_repair` counts it: the free-space trees and the free
 * lists — a block moved onto a free list is still free. */
static uint64_t free_space(struct xfs *fs) {
    uint64_t n = free_blocks(fs);
    for (uint32_t agno = 0; agno < fs->agcount; agno++) {
        struct bbuf *b;
        uint8_t *agf;
        must(xfs_agf_get(fs, agno, &b, &agf), "an AGF");
        n += xfs_be32(agf + XFS_AGF_FLCOUNT);
        bcache_put(fs->cache, b);
    }
    return n;
}

static uint64_t take_extent(struct xfs *fs, uint32_t len, uint32_t *agno, uint32_t *agbno) {
    *agno = 0;
    must(xfs_alloc_somewhere(fs, agno, len, 0, agbno), "an extent to free later");
    return ((uint64_t)*agno << fs->agblklog) | *agbno;
}

/* Logs the items, leaves no unmount record, and mounts again. */
static void crash_with(struct xfs *fs, const struct xfs_log_region *r, uint32_t n) {
    static struct xfs again;
    must(xfs_flush(fs), "a checkpoint before the crash"); /* the replay is these items alone */
    fs->skip_unmount_record = true;
    must(xfs_log_regions(fs, r, n, n), "the intents' transaction");
    must(xfs_flush(fs), "flush before the crash");
    bcache_invalidate(fs->cache);
    must(xfs_mount(&again, fs->cache), "mount after the crash");
    must(xfs_writable(&again) ? KERR_OK : KERR_ROFS, "a writable mount after the replay");
    *fs = again;
}

static void step_efi(struct xfs *fs) {
    uint8_t efi[32], efd[32];
    uint32_t agno = 0, agbno = 0;
    uint64_t before = free_space(fs), fsb = take_extent(fs, 8u, &agno, &agbno);
    free_intent(efi, 0x1236u, 0x4546490000000001ull, fsb, 8u);
    crash_with(fs, (struct xfs_log_region[]){{efi, sizeof efi}}, 1u);
    if (free_space(fs) != before) {
        fprintf(stderr, "xfs_writecheck: an unfinished intent left %llu free, want %llu\n",
                (unsigned long long)free_space(fs), (unsigned long long)before);
        exit(1);
    }
    fsb = take_extent(fs, 8u, &agno, &agbno);
    must(xfs_free_extent(fs, agno, agbno, 8u), "an extent freed before the log says so");
    free_intent(efi, 0x1236u, 0x4546490000000002ull, fsb, 8u);
    free_intent(efd, 0x1237u, 0x4546490000000002ull, fsb, 8u);
    crash_with(fs, (struct xfs_log_region[]){{efi, sizeof efi}, {efd, sizeof efd}}, 2u);
    if (free_space(fs) != before) {
        fprintf(stderr, "xfs_writecheck: a finished intent was freed again\n");
        exit(1);
    }
    printf("xfs_writecheck: an unfinished free intent was finished, a finished one left\n");
}

/* On test/testdata/linux_dirty_log.img (scripts/make_linux_log.sh): the
 * mount replayed a log Linux left dirty — this program refuses a mount
 * that came up read-only — and the files are what the log says: of
 * /d/f000..f199 the odd ones remain, owned by 1000 + i % 3 (a chown is
 * logged); /big was cut to 8 KiB and /frag emptied (a truncate is logged).
 * Sizes from plain writes are not checked: Linux records a size when the
 * data is written back, which the guest's shutdown came before — so a crash
 * leaves those files short, as it would on Linux. Then one more file is
 * written over the replayed state. Skipped on images without /d. */
static void step_linuxlog(struct xfs *fs) {
    struct xfs_inode ip, root;
    char path[24];
    if (xfs_path_lookup(fs, "/d", &ip) == KERR_NOENT) {
        if (getenv("XFS_WRITECHECK_LINUXLOG") != NULL) {
            fprintf(stderr, "xfs_writecheck: /d is missing: the log was not replayed\n");
            exit(1);
        }
        return;
    }
    for (uint32_t i = 0; i < 200u; i++) {
        int rc;
        snprintf(path, sizeof path, "/d/f%03u", i);
        rc = xfs_path_lookup(fs, path, &ip);
        if (i % 2u == 0 ? rc != KERR_NOENT
                        : rc != KERR_OK || ip.uid != 1000u + i % 3u) {
            fprintf(stderr, "xfs_writecheck: %s after replay: rc %d, %llu bytes, uid %u\n", path,
                    rc, (unsigned long long)ip.size, ip.uid);
            exit(1);
        }
    }
    must(xfs_path_lookup(fs, "/big", &ip), "/big");
    must(ip.size == 8192u ? KERR_OK : KERR_IO, "/big's replayed size");
    must(xfs_path_lookup(fs, "/frag", &ip), "/frag");
    must(ip.size == 0 ? KERR_OK : KERR_IO, "/frag's replayed size");
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "after-replay", 9000u, 4096u);
    must_read_back(fs, lookup(fs, "/after-replay"), 9000u);
    printf("xfs_writecheck: a log Linux left dirty was replayed and written over\n");
}

/* A directory past what one node and one free block describe: 200,000
 * names of 40 bytes, which is ~2,800 data blocks (a second free block past
 * 2,016) and a hash index whose root fills at ~177,000 names (a level of
 * nodes under it). Every other name is then removed and both halves are
 * looked up, and then the rest go, emptying leaves and nodes on the way.
 * A minute and a 1 GiB image, so it runs only when asked for
 * (`XFS_WRITECHECK_BIGDIR`); `xfs_repair` judges the result. */
#define BIGDIR_NAMES 200000u

static void bigdir_name(char *out, size_t room, uint32_t i) {
    snprintf(out, room, "a-directory-entry-with-a-long-name-%06u", i);
}

/* Whether name `i` is in /bigdir, as wanted. */
static void bigdir_expect(struct xfs *fs, uint64_t dirino, uint32_t i, bool present) {
    struct xfs_inode dir;
    uint64_t ino = 0;
    char name[48];
    bigdir_name(name, sizeof name, i);
    read_inode(fs, dirino, &dir);
    if ((xfs_dir_lookup(fs, &dir, name, (uint32_t)strlen(name), &ino) == KERR_OK) != present) {
        fprintf(stderr, "xfs_writecheck: %s is %s\n", name, present ? "missing" : "still there");
        exit(1);
    }
}

/* Removes names from `first` on, `step` apart. */
static void bigdir_remove(struct xfs *fs, uint64_t dirino, uint32_t first, uint32_t step) {
    char name[48];
    for (uint32_t i = first; i < BIGDIR_NAMES; i += step) {
        struct xfs_inode dir;
        read_inode(fs, dirino, &dir);
        bigdir_name(name, sizeof name, i);
        must(xfs_unlink(fs, &dir, name, (uint32_t)strlen(name), NOW), "unlink bigdir");
    }
}

/* The hash index root's level: 1 when it names leaves, 2 with nodes under. */
static uint32_t bigdir_index_level(struct xfs *fs, uint64_t dirino) {
    struct xfs_inode dir;
    uint64_t fsb = 0;
    read_inode(fs, dirino, &dir);
    must(xfs_dir_raw_load(fs, &dir, fs->dir_leaf_block, &fsb), "the index root");
    return xfs_be16(fs->dirblock + fs->da_level);
}

/* Whether the free index has its second block (data blocks past 2,016). */
static bool bigdir_has_second_free_block(struct xfs *fs, uint64_t dirino) {
    struct xfs_inode dir;
    uint64_t fsb = 0;
    read_inode(fs, dirino, &dir);
    return xfs_dir_raw_load(fs, &dir, fs->dir_free_block + fs->dirblocks, &fsb) == KERR_OK &&
           xfs_be32(fs->dirblock) == xfs_magic_for(fs, XFS_BLK_DIR_FREE);
}

/* Names made and removed in a directory small enough to live in its inode,
 * two thousand times over, short names and long: each new entry must take a
 * place under the ones that stay, not climb past them. What is left at the
 * end is for `xfs_repair` to read ("offsets too high" is its word for the
 * climb; the kernel's own power-cut run met it in /churn, 2026-12-25). */
static void step_sfchurn(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t home, made;
    char name[48];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "sfchurn", 7u, NOW, &home), "mkdir sfchurn");
    for (uint32_t i = 0; i < 2000u; i++) {
        snprintf(name, sizeof name, i % 3u == 0 ? "a-rather-longer-name-%u" : "d%u", i % 7u);
        read_inode(fs, home, &dir);
        must(xfs_mkdir(fs, &dir, name, (uint32_t)strlen(name), NOW, &made), "mkdir in sfchurn");
        if (i >= 4u) {
            snprintf(name, sizeof name, (i - 4u) % 3u == 0 ? "a-rather-longer-name-%u" : "d%u", (i - 4u) % 7u);
            read_inode(fs, home, &dir);
            must(xfs_rmdir(fs, &dir, name, (uint32_t)strlen(name), NOW), "rmdir in sfchurn");
        }
    }
}

/* rmdir: an empty short-form directory, a nested pair (the full one
 * refused first), and a block directory emptied of 300 entries — each
 * removed, with the parent's link count given back. xfs_repair judges. */
static void step_rmdir(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t outer, inner, big;
    char name[48];
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "rmempty", 7u, NOW, &outer), "mkdir rmempty");
    read_inode(fs, fs->rootino, &root);
    must(xfs_rmdir(fs, &root, "rmempty", 7u, NOW), "rmdir an empty directory");
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "rmouter", 7u, NOW, &outer), "mkdir rmouter");
    read_inode(fs, outer, &dir);
    must(xfs_mkdir(fs, &dir, "inner", 5u, NOW, &inner), "mkdir inner");
    read_inode(fs, fs->rootino, &root);
    if (xfs_rmdir(fs, &root, "rmouter", 7u, NOW) != KERR_NOTEMPTY) {
        must(KERR_INVAL, "rmdir of a full directory must be ENOTEMPTY");
    }
    read_inode(fs, outer, &dir);
    must(xfs_rmdir(fs, &dir, "inner", 5u, NOW), "rmdir inner");
    read_inode(fs, fs->rootino, &root);
    must(xfs_rmdir(fs, &root, "rmouter", 7u, NOW), "rmdir rmouter");
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "rmbig", 5u, NOW, &big), "mkdir rmbig");
    fill_directory(fs, big, 300u);
    for (uint32_t i = 0; i < 300u; i++) {
        read_inode(fs, big, &dir);
        snprintf(name, sizeof name, "entry-with-a-long-name-%04u", i);
        must(xfs_unlink(fs, &dir, name, (uint32_t)strlen(name), NOW), "unlink rmbig");
    }
    read_inode(fs, fs->rootino, &root);
    must(xfs_rmdir(fs, &root, "rmbig", 5u, NOW), "rmdir an emptied block directory");
}

static void step_bigdir(struct xfs *fs) {
    struct xfs_inode root, dir;
    uint64_t dirino, ino;
    char name[48];
    if (getenv("XFS_WRITECHECK_BIGDIR") == NULL) {
        return;
    }
    read_inode(fs, fs->rootino, &root);
    must(xfs_mkdir(fs, &root, "bigdir", 6u, NOW, &dirino), "mkdir bigdir");
    for (uint32_t i = 0; i < BIGDIR_NAMES; i++) {
        read_inode(fs, dirino, &dir);
        bigdir_name(name, sizeof name, i);
        must(xfs_create(fs, &dir, name, (uint32_t)strlen(name), 0100644, NOW, &ino), name);
    }
    printf("xfs_writecheck: %u names, index root level %u\n", BIGDIR_NAMES,
           bigdir_index_level(fs, dirino));
    if (bigdir_index_level(fs, dirino) < 2u || !bigdir_has_second_free_block(fs, dirino)) {
        fprintf(stderr, "xfs_writecheck: the index never grew a level of nodes, or the free "
                        "index a second block\n");
        exit(1);
    }
    bigdir_remove(fs, dirino, 0, 2u);
    for (uint32_t i = 0; i < BIGDIR_NAMES; i += 997u) {
        bigdir_expect(fs, dirino, i, i % 2u == 1u);
    }
    bigdir_remove(fs, dirino, 1u, 2u);
    bigdir_expect(fs, dirino, BIGDIR_NAMES - 1u, false);
    printf("xfs_writecheck: every name removed again\n");
}

/* On a `-i size=1024` image made with /big (a shortform directory whose
 * fork, 848 bytes, is past the 412 an inode caches) and /beside: every name
 * in /big is found — its fork is read from the inode's block — and one more
 * is added, which turns the directory from shortform into a block through
 * the same uncached fork. It used to be refused per inode. Skipped on
 * images without /big. */
static void step_bigfork(struct xfs *fs) {
    struct xfs_inode ip, root, big;
    uint64_t ino = 0;
    char path[48];
    int rc = xfs_path_lookup(fs, "/big", &big);
    if (rc == KERR_NOENT) {
        return;
    }
    must(rc, "/big, a fork over the inode cache");
    for (uint32_t i = 1; i <= 25u; i++) {
        snprintf(path, sizeof path, "/big/name-of-entry-%02u", i);
        must(xfs_path_lookup(fs, path, &ip), path);
    }
    must(xfs_create(fs, &big, "one-more-after-the-inode-is-full", 32u, 0100644, NOW, &ino),
         "a name added to /big");
    must(xfs_path_lookup(fs, "/big/one-more-after-the-inode-is-full", &ip), "the added name");
    must(xfs_path_lookup(fs, "/big/name-of-entry-25", &ip), "an old name after the conversion");
    must(xfs_path_lookup(fs, "/beside/s1", &ip), "a small directory beside the big one");
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "after-big", 9000u, 4096u);
    must_read_back(fs, lookup(fs, "/after-big"), 9000u);
    read_inode(fs, lookup(fs, "/big"), &big);
    printf("xfs_writecheck: /big read through its uncached fork, now format %u\n", big.format);
}

/* ── repair (ROADMAP §3 R1–R4) ────────────────────────────────────────────
 *
 * Each step damages what it made, the way the board's power cut did — an
 * inode core overwritten with bytes that are not an inode — then repairs it
 * with this kernel's own repair, mounts it normally again and reads back
 * what must have survived; the script's `xfs_repair -n` then judges the
 * result. Without a reverse map a bad inode's blocks cannot be found, so
 * there the repair must refuse, and the step puts the bytes back. */

#define REPAIR_ARENA (64u << 20)

static uint8_t repair_arena[REPAIR_ARENA];

/* A 64-bit FNV-1a of the whole image file, for "nothing was written". */
static uint64_t image_hash(void) {
    static uint8_t buf[1u << 20];
    uint64_t h = 0xcbf29ce484222325ull;
    ssize_t n;
    for (off_t at = 0; (n = pread(image_fd, buf, sizeof buf, at)) > 0; at += n) {
        for (ssize_t i = 0; i < n; i++) {
            h = (h ^ buf[i]) * 0x100000001b3ull;
        }
    }
    return h;
}

/* Whether the superblock on the image (not in the cache) says NEEDSREPAIR. */
static bool flagged_on_disk(void) {
    uint8_t in[4];
    if (pread(image_fd, in, sizeof in, XFS_SB_FEAT_INCOMPAT) != (ssize_t)sizeof in) {
        return false;
    }
    return (xfs_be32(in) & XFS_FEAT_IN_NEEDSREPAIR) != 0;
}

/* Flushes, forgets the cache and mounts again, normally or for repair;
 * `want` is what the mount must answer. */
static void remount(struct xfs *fs, bool for_repair, int want) {
    static struct xfs again;
    struct bcache *c = fs->cache;
    int rc;
    must(xfs_flush(fs), "flush before remounting");
    bcache_invalidate(c);
    again = (struct xfs){.repair_mount = for_repair};
    rc = xfs_mount(&again, c);
    if (rc != want) {
        fprintf(stderr, "xfs_writecheck: %s mount answered %d, want %d\n",
                for_repair ? "a repair" : "a normal", rc, want);
        exit(1);
    }
    if (rc == KERR_OK) {
        *fs = again;
    }
}

/* Overwrites inode `ino`'s whole core with bytes that are not an inode —
 * `81 c7 …`, the magic the board's damaged inodes read as — keeping a copy
 * in `saved` for the steps that must put it back. */
static void damage_inode(struct xfs *fs, uint64_t ino, uint8_t *saved) {
    struct bbuf *b;
    uint64_t block;
    uint32_t boffset;
    xfs_inode_place(fs, ino, &block, &boffset);
    /* An inode changed by an operation that still waits for the log owes its checksum (xfs_reseal): what is
     * kept to put back must be the inode as it goes to the disk, so the log is made first. */
    must(xfs_flush(fs), "the inode as it goes to the disk, before the damage");
    must(bcache_get(fs->cache, block, &b), "reading the inode to damage");
    memcpy(saved, b->data + boffset, fs->inodesize);
    for (uint32_t i = 0; i < fs->inodesize; i++) {
        b->data[boffset + i] = (uint8_t)(i % 2u == 0 ? 0x81u : 0xc7u) ^ (uint8_t)(i / 2u);
    }
    bcache_dirty(b);
    bcache_put(fs->cache, b);
    must(xfs_flush(fs), "flush the damage");
}

/* Puts a damaged inode's bytes back and the flag down: what a step does on
 * a filesystem the repair rightly refused. */
static void undo_damage(struct xfs *fs, uint64_t ino, const uint8_t *saved) {
    struct bbuf *b;
    uint64_t block;
    uint32_t boffset;
    xfs_inode_place(fs, ino, &block, &boffset);
    must(bcache_get(fs->cache, block, &b), "reading the inode to restore");
    memcpy(b->data + boffset, saved, fs->inodesize);
    bcache_dirty(b);
    bcache_put(fs->cache, b);
    must(xfs_needsrepair_set(fs, false), "clearing NEEDSREPAIR after the undo");
    remount(fs, false, KERR_OK);
}

/* A wait in a run with one thread is a holder waiting for itself: a lock bug
 * the live repair must not have, so it ends the run rather than hang it. */
static void one_thread_wait(void *self, const void *chan) {
    (void)self;
    (void)chan;
    fprintf(stderr, "xfs_writecheck: a lock waited with one thread: it waits for itself\n");
    exit(1);
}

static uint64_t one_thread_who(void *self) {
    (void)self;
    return 1u;
}

static struct xfs_boot_mount boot_policy(enum xfs_boot_repair mode);
static uint32_t live_repairs;

/* **The live repair (L3, B1)** in place of the boot's, when
 * XFS_WRITECHECK_LIVE is set: `xfs_repair_live` with a lock installed, so the
 * volume is held shared and every object the repair changes locked — the
 * steps' own expectations and `xfs_repair -n` then judge it. */
static int repair_live(struct xfs *fs, struct xfs_repair_report *r) {
    static struct rwlock lock;
    struct xfs_boot_mount b = boot_policy(XFS_BOOT_REPAIR_FORCE);
    int rc;
    rwlock_init(&lock, (struct sleep_port){.wait = one_thread_wait, .who = one_thread_who});
    xfs_set_lock(fs, &lock);
    rc = xfs_repair_live(fs, &b, "the test volume (live)", r);
    xfs_set_lock(fs, NULL);
    live_repairs++;
    return rc;
}

static int run_repair(struct xfs *fs, bool check_only, struct xfs_repair_report *r) {
    struct xfs_repair_opts o = {.check_only = check_only, .arena = repair_arena,
                                .arena_bytes = sizeof repair_arena, .now_s = NOW};
    if (!check_only && getenv("XFS_WRITECHECK_LIVE") != NULL) {
        return repair_live(fs, r);
    }
    return xfs_repair(fs, &o, r);
}

/* Whether two reports say the same thing, field by field. */
static bool same_report(const struct xfs_repair_report *a, const struct xfs_repair_report *b) {
    bool refused = (a->refused == NULL) == (b->refused == NULL) &&
                   (a->refused == NULL || strcmp(a->refused, b->refused) == 0);
    return refused && a->header_faults == b->header_faults &&
           a->groups_damaged == b->groups_damaged && a->groups_rebuilt == b->groups_rebuilt &&
           a->chunks_found == b->chunks_found && a->records_salvaged == b->records_salvaged &&
           a->inodes_unfound == b->inodes_unfound && a->chunks == b->chunks &&
           a->inodes_checked == b->inodes_checked && a->inodes_bad == b->inodes_bad &&
           a->free_inodes_reset == b->free_inodes_reset && a->extents_freed == b->extents_freed &&
           a->blocks_freed == b->blocks_freed && a->files_recovered == b->files_recovered &&
           a->blocks_recovered == b->blocks_recovered && a->dirs_salvaged == b->dirs_salvaged &&
           a->entries_salvaged == b->entries_salvaged &&
           a->entries_removed == b->entries_removed && a->orphans_linked == b->orphans_linked &&
           a->nlinks_fixed == b->nlinks_fixed && a->dotdot_fixed == b->dotdot_fixed;
}

static void expect(bool ok, const struct xfs_repair_report *r, const char *what);
static uint32_t live_checks;

/* **A check-only run, through both paths (ROADMAP §3 L2).** The boot's —
 * `xfs_repair` with `check_only`, which `minikern.xfs_repair=check` runs — and
 * then the live check (`xfs_check_live`) of the same mounted volume, which
 * must find exactly the same and leave the image as it was. Every check-only
 * run below goes through here, so every damaged image the boot check is
 * judged on judges the live check too, and every sound one must be clean for
 * both. The cache is flushed first on a writable mount, as the live check
 * itself does, so the hash compares only what the checks write: nothing. */
static int run_check(struct xfs *fs, struct xfs_repair_report *r) {
    struct xfs_repair_report live;
    struct xfs_boot_mount b = boot_policy(XFS_BOOT_REPAIR_CHECK);
    uint64_t before;
    int rc, live_rc;
    if (xfs_writable(fs)) {
        must(xfs_flush(fs), "flush before a check");
    }
    before = image_hash();
    rc = run_repair(fs, true, r);
    live_rc = xfs_check_live(fs, &b, "the test volume (live)", &live);
    expect(live_rc == rc && same_report(r, &live), &live,
           "the live check did not find what the boot check found");
    expect(image_hash() == before, &live, "a check wrote to the image");
    live_checks++;
    return rc;
}

/* Fails the run when `ok` is false, printing the report. */
static void expect(bool ok, const struct xfs_repair_report *r, const char *what) {
    if (!ok) {
        fprintf(stderr, "xfs_writecheck: %s — bad %u, removed %u, extents %u, salvaged %u/%u, "
                "orphans %u, links %u, '..' %u, header %u, refused: %s\n", what, r->inodes_bad,
                r->entries_removed, r->extents_freed, r->dirs_salvaged, r->entries_salvaged,
                r->orphans_linked, r->nlinks_fixed, r->dotdot_fixed, r->header_faults,
                r->refused != NULL ? r->refused : "-");
        exit(1);
    }
}

/* `/lost+found/<ino>.recovered` holds what bad file `ino` held: the
 * payload's first `len` bytes, then zeroes to its size — `len` rounded up
 * to whole blocks, since the true size died with the inode — and mode
 * 0600. `whole`: the file was the payload end to end, read and compared
 * here; otherwise only its size and mode are, and the caller reads it. Its
 * inode. */
static uint64_t expect_recovered(struct xfs *fs, uint64_t ino, uint32_t len, bool whole) {
    static const uint8_t zeroes[65536];
    struct xfs_inode ip;
    char path[64];
    uint64_t want = ((uint64_t)len + fs->blocksize - 1u) / fs->blocksize * fs->blocksize;
    /* A number freed by an earlier step's repair is used again, and its
     * name taken: the repair then adds `.2`, `.3`, …; the newest is this one. */
    for (uint32_t n = 9u; n >= 1u; n--) {
        snprintf(path, sizeof path, n >= 2u ? "/lost+found/%llu.recovered.%u"
                                            : "/lost+found/%llu.recovered",
                 (unsigned long long)ino, n);
        if (n == 1u || xfs_path_lookup(fs, path, &ip) == KERR_OK) {
            break;
        }
    }
    must(xfs_path_lookup(fs, path, &ip), path);
    if (ip.size != want || (ip.mode & 0177777u) != 0100600u || ip.nlink != 1u) {
        fprintf(stderr, "xfs_writecheck: %s: size %llu (want %llu), mode %o, %u links\n", path,
                (unsigned long long)ip.size, (unsigned long long)want, ip.mode, ip.nlink);
        exit(1);
    }
    if (!whole) {
        return ip.ino; /* not the payload end to end: the caller reads it */
    }
    must_read_back(fs, ip.ino, len);
    if (want > len) {
        must_match(fs, ip.ino, len, zeroes, (uint32_t)(want - len), "a recovered file's tail");
    }
    return ip.ino;
}

/* **The common start of every damage step**: the damage, the read that
 * meets it (R1: `EUCLEAN`, and the flag on the disk at once), the normal
 * mount refused, and the mount for repair. False on a filesystem without a
 * reverse map, where the repair is shown to refuse and the bytes go back. */
static bool damaged_and_flagged(struct xfs *fs, const uint64_t *inos, uint32_t n,
                                const char *path) {
    static uint8_t saved[4][2048];
    struct xfs_inode ip;
    struct xfs_repair_report r;
    for (uint32_t i = 0; i < n; i++) {
        damage_inode(fs, inos[i], saved[i]);
    }
    remount(fs, false, KERR_OK);
    expect(!flagged_on_disk(), &(struct xfs_repair_report){0}, "flagged before any read");
    expect(xfs_path_lookup(fs, path, &ip) == KERR_UCLEAN, &(struct xfs_repair_report){0},
           "reading the damaged inode did not answer EUCLEAN");
    expect(flagged_on_disk(), &(struct xfs_repair_report){0}, "NEEDSREPAIR not on the disk");
    remount(fs, false, KERR_NOTSUP);
    remount(fs, true, KERR_OK);
    if (fs->has_rmapbt) {
        return true;
    }
    expect(run_repair(fs, false, &r) == KERR_NOTSUP && r.refused != NULL, &r,
           "a repair without a reverse map did not refuse");
    for (uint32_t i = n; i-- > 0;) {
        undo_damage(fs, inos[i], saved[i]);
    }
    printf("xfs_writecheck: no reverse map: repair refused (%s), damage undone\n", r.refused);
    return false;
}

/* Repairs for real and mounts normally again, which must now work; then a
 * check-only run must find nothing more — the repair is its own judge too. */
static void repair_and_remount(struct xfs *fs, struct xfs_repair_report *r) {
    struct xfs_repair_report again;
    expect(run_repair(fs, false, r) == KERR_OK, r, "the repair failed");
    expect(!flagged_on_disk(), r, "NEEDSREPAIR still on the disk after the repair");
    remount(fs, false, KERR_OK);
    expect(run_check(fs, &again) == KERR_OK && xfs_repair_fixes(&again) == 0, &again,
           "a second look after the repair found more");
}

/* A filesystem with nothing wrong: check-only and repair both find
 * nothing, and the image is the same byte for byte afterwards. */
static void step_repairclean(struct xfs *fs) {
    struct xfs_repair_report r;
    uint64_t before;
    must(xfs_flush(fs), "flush before the clean repair");
    before = image_hash();
    expect(run_check(fs, &r) == KERR_OK && xfs_repair_fixes(&r) == 0, &r,
           "check-only found something on a sound filesystem");
    expect(run_repair(fs, false, &r) == KERR_OK && xfs_repair_fixes(&r) == 0, &r,
           "repair changed a sound filesystem");
    must(xfs_flush(fs), "flush after the clean repair");
    expect(image_hash() == before, &r, "a repair that found nothing wrote to the image");
    printf("xfs_writecheck: repair of a sound filesystem: %u chunks, %llu inodes, nothing done\n",
           r.chunks, (unsigned long long)r.inodes_checked);
}

/* R1 and check-only: a damaged file's read fails `EUCLEAN` and flags the
 * superblock; check-only reports the inode, its entry and the data it would
 * recover, and writes nothing; the repair then removes the entry and
 * recovers the data. */
static void step_repairflag(struct xfs *fs) {
    struct xfs_inode root;
    struct xfs_repair_report r;
    uint64_t ino, before;
    read_inode(fs, fs->rootino, &root);
    ino = make_file(fs, &root, "flagged", 20000u, 4096u);
    if (!damaged_and_flagged(fs, &ino, 1u, "/flagged")) {
        return;
    }
    before = image_hash();
    expect(run_check(fs, &r) == KERR_UCLEAN && r.inodes_bad == 1u &&
               r.entries_removed == 1u && r.files_recovered == 1u && r.blocks_recovered == 5u,
           &r, "check-only did not report the inode, its entry and its data");
    expect(image_hash() == before, &r, "check-only wrote to the image");
    repair_and_remount(fs, &r);
    read_inode(fs, fs->rootino, &root);
    expect(xfs_path_lookup(fs, "/flagged", &root) == KERR_NOENT, &r, "the entry survived");
    (void)expect_recovered(fs, ino, 20000u, true);
    printf("xfs_writecheck: R1 flag, check-only unchanged, repaired, its data recovered\n");
}

/* Two files written in turns, so each has many extents. */
static void interleave(struct xfs *fs, uint64_t a, uint64_t b, uint32_t len, uint32_t chunk) {
    for (uint32_t off = 0; off < len; off += chunk) {
        struct xfs_inode ip;
        uint32_t put, n = len - off < chunk ? len - off : chunk;
        read_inode(fs, a, &ip);
        must(xfs_file_write(fs, &ip, off, payload + off, n, &put), "an interleaved write");
        read_inode(fs, b, &ip);
        must(xfs_file_write(fs, &ip, off, payload + off, n, &put), "an interleaved write");
    }
}

static uint64_t create_in(struct xfs *fs, uint64_t dirino, const char *name, uint16_t mode) {
    struct xfs_inode dir;
    uint64_t ino;
    read_inode(fs, dirino, &dir);
    if ((mode & 0170000u) == 0040000u) {
        must(xfs_mkdir(fs, &dir, name, (uint32_t)strlen(name), NOW, &ino), name);
    } else {
        must(xfs_create(fs, &dir, name, (uint32_t)strlen(name), mode, NOW, &ino), name);
    }
    return ino;
}

/* A file of many extents made bad: its entry gone, its data recovered whole
 * into `/lost+found/<ino>.recovered` from the reverse map, its fork b-tree
 * blocks back (which `xfs_repair -n` judges), the file beside it intact. */
static void step_repairbadinode(struct xfs *fs) {
    struct xfs_repair_report r;
    struct xfs_inode ip;
    uint64_t victim = create_in(fs, fs->rootino, "victim", 0100644);
    uint64_t keeper = create_in(fs, fs->rootino, "keeper", 0100644);
    interleave(fs, victim, keeper, 400000u, 8192u);
    if (!damaged_and_flagged(fs, &victim, 1u, "/victim")) {
        return;
    }
    repair_and_remount(fs, &r);
    expect(r.inodes_bad == 1u && r.entries_removed == 1u && r.files_recovered == 1u &&
               r.blocks_recovered == (400000u + BS - 1u) / BS && r.orphans_linked == 0u,
           &r, "the bad file was not recovered as expected");
    expect(xfs_path_lookup(fs, "/victim", &ip) == KERR_NOENT, &r, "/victim survived");
    (void)expect_recovered(fs, victim, 400000u, true);
    must_read_back(fs, keeper, 400000u);
    printf("xfs_writecheck: a bad file of many extents recovered: %llu blocks kept, "
           "%u fork extents (%llu blocks) freed\n", (unsigned long long)r.blocks_recovered,
           r.extents_freed, (unsigned long long)r.blocks_freed);
}

/* The directory `/var/lib` (made when absent) and its inode. */
static uint64_t var_lib(struct xfs *fs) {
    struct xfs_inode ip;
    if (xfs_path_lookup(fs, "/var/lib", &ip) == KERR_OK) {
        return ip.ino;
    }
    if (xfs_path_lookup(fs, "/var", &ip) != KERR_OK) {
        (void)create_in(fs, fs->rootino, "var", 0040755);
        must(xfs_path_lookup(fs, "/var", &ip), "/var");
    }
    return create_in(fs, ip.ino, "lib", 0040755);
}

#define BINNACLE_SMALL 40u

/* What `/var/lib/binnacle` holds: a 4 MiB database in many extents, its
 * journal files, forty small files and a subdirectory with a file. */
struct binnacle {
    uint64_t dir, db, wal, shm, sub, subfile;
    uint64_t small[BINNACLE_SMALL];
};

static void make_binnacle(struct xfs *fs, struct binnacle *b, const char *at, uint32_t db_len) {
    struct xfs_inode dir;
    char name[32];
    b->dir = create_in(fs, var_lib(fs), at, 0040755);
    b->db = create_in(fs, b->dir, "binnacle.db", 0100644);
    snprintf(name, sizeof name, "%s-spacer", at);
    interleave(fs, b->db, create_in(fs, fs->rootino, name, 0100644), db_len, 65536u);
    read_inode(fs, b->dir, &dir);
    b->wal = make_file(fs, &dir, "binnacle.db-wal", 100000u, 4096u);
    read_inode(fs, b->dir, &dir);
    b->shm = make_file(fs, &dir, "binnacle.db-shm", 32768u, 32768u);
    for (uint32_t i = 0; i < BINNACLE_SMALL; i++) {
        snprintf(name, sizeof name, "f%02u", i);
        read_inode(fs, b->dir, &dir);
        b->small[i] = make_file(fs, &dir, name, 100u + i, 4096u);
    }
    b->sub = create_in(fs, b->dir, "cache", 0040755);
    b->subfile = create_in(fs, b->sub, "x", 0100644);
}

/* `/lost+found/<ino>` must be inode `ino`. */
static void expect_found(struct xfs *fs, uint64_t ino) {
    char path[48];
    struct xfs_inode ip;
    snprintf(path, sizeof path, "/lost+found/%llu", (unsigned long long)ino);
    must(xfs_path_lookup(fs, path, &ip), path);
    expect(ip.ino == ino, &(struct xfs_repair_report){0}, "a salvaged name names another inode");
}

/* A salvaged directory: its `..` is `/lost+found` and it still holds `file`. */
static void expect_reparented(struct xfs *fs, uint64_t dirino, uint64_t lf, uint64_t file) {
    struct xfs_inode ip;
    uint64_t parent = 0, x = 0;
    read_inode(fs, dirino, &ip);
    must(xfs_dir_lookup(fs, &ip, "..", 2u, &parent), "the salvaged subdirectory's ..");
    must(xfs_dir_lookup(fs, &ip, "x", 1u, &x), "the salvaged subdirectory's file");
    expect(parent == lf && x == file, &(struct xfs_repair_report){0},
           "the salvaged subdirectory is not parented in /lost+found");
}

/* Every child salvaged whole, the subdirectory re-parented. */
static void expect_binnacle_salvaged(struct xfs *fs, const struct binnacle *b, bool db_bad,
                                     uint32_t db_len) {
    struct xfs_inode lf;
    must(xfs_path_lookup(fs, "/lost+found", &lf), "/lost+found");
    if (db_bad) {
        (void)expect_recovered(fs, b->db, db_len, true);
    } else {
        expect_found(fs, b->db);
        must_read_back(fs, b->db, db_len);
    }
    expect_found(fs, b->wal);
    must_read_back(fs, b->wal, 100000u);
    expect_found(fs, b->shm);
    must_read_back(fs, b->shm, 32768u);
    for (uint32_t i = 0; i < BINNACLE_SMALL; i++) {
        expect_found(fs, b->small[i]);
        must_read_back(fs, b->small[i], 100u + i);
    }
    expect_found(fs, b->sub);
    expect_reparented(fs, b->sub, lf.ino, b->subfile);
    expect((lf.mode & 07777u) == 0700u && lf.nlink >= 3u, &(struct xfs_repair_report){0},
           "/lost+found's mode or link count");
}

/* **The board's case.** `/var/lib/binnacle`'s inode overwritten: the
 * directory is cleared, `/var/lib` no longer names it (so it can be made
 * again — on the board `mkdir` answered `EEXIST`), and everything it held is
 * in `/lost+found` under its inode number with its contents whole. */
static void step_repairbaddir(struct xfs *fs) {
    static struct binnacle b;
    struct xfs_repair_report r;
    struct xfs_inode lib;
    uint64_t again;
    uint32_t blocks;
    make_binnacle(fs, &b, "binnacle", sizeof payload);
    read_inode(fs, b.dir, &lib);
    blocks = lib.format == XFS_DINODE_FMT_LOCAL ? 0u : 1u; /* shortform: its names die with it */
    if (!damaged_and_flagged(fs, &b.dir, 1u, "/var/lib/binnacle")) {
        return;
    }
    repair_and_remount(fs, &r);
    expect(r.inodes_bad == 1u && r.dirs_salvaged == blocks &&
               r.entries_salvaged == blocks * (BINNACLE_SMALL + 4u) && r.entries_removed == 1u &&
               r.orphans_linked == BINNACLE_SMALL + 4u,
           &r, "the bad directory was not salvaged as expected");
    expect_binnacle_salvaged(fs, &b, false, sizeof payload);
    must(xfs_path_lookup(fs, "/var/lib", &lib), "/var/lib");
    must(xfs_mkdir(fs, &lib, "binnacle", 8u, NOW, &again), "making /var/lib/binnacle again");
    printf("xfs_writecheck: /var/lib/binnacle salvaged: %u entries into /lost+found\n",
           r.entries_salvaged);
}

/* `/var/lib/small`: a 1 MiB database in many extents and two small files,
 * few enough to stay shortform; its children in `kids`. */
static uint64_t make_small_dir(struct xfs *fs, uint64_t kids[3]) {
    struct xfs_inode dir;
    uint64_t d = create_in(fs, var_lib(fs), "small", 0040755);
    kids[0] = create_in(fs, d, "small.db", 0100644);
    interleave(fs, kids[0], create_in(fs, fs->rootino, "small-spacer", 0100644), 1u << 20,
               65536u);
    read_inode(fs, d, &dir);
    kids[1] = make_file(fs, &dir, "a", 5000u, 4096u);
    read_inode(fs, d, &dir);
    kids[2] = make_file(fs, &dir, "b", 0u, 4096u);
    read_inode(fs, d, &dir);
    expect(dir.format == XFS_DINODE_FMT_LOCAL, &(struct xfs_repair_report){0},
           "/var/lib/small is not shortform");
    return d;
}

/* The board's case if `/var/lib/binnacle` was still **shortform**: its
 * entries were in the inode that died, so nothing names its files — they
 * are found as inodes nothing names and still reach `/lost+found` whole. */
static void step_repairbadsfdir(struct xfs *fs) {
    struct xfs_repair_report r;
    uint64_t kids[3];
    uint64_t d = make_small_dir(fs, kids);
    if (!damaged_and_flagged(fs, &d, 1u, "/var/lib/small")) {
        return;
    }
    repair_and_remount(fs, &r);
    expect(r.inodes_bad == 1u && r.dirs_salvaged == 0u && r.orphans_linked == 3u &&
               r.entries_removed == 1u,
           &r, "the shortform directory's files were not all found");
    for (uint32_t i = 0; i < 3u; i++) {
        expect_found(fs, kids[i]);
    }
    must_read_back(fs, kids[0], 1u << 20);
    must_read_back(fs, kids[1], 5000u);
    printf("xfs_writecheck: a shortform directory's three files found by number\n");
}

/* A directory of `n` empty files: past shortform when `n` is large. */
static uint64_t make_full_dir(struct xfs *fs, uint64_t parent, const char *name, uint32_t n) {
    char file[24];
    uint64_t dir = create_in(fs, parent, name, 0040755);
    for (uint32_t i = 0; i < n; i++) {
        snprintf(file, sizeof file, "entry-%03u", i);
        (void)create_in(fs, dir, file, 0100644);
    }
    return dir;
}

/* `/lost+found`, made beforehand when absent — so that the repair does not
 * make it from the inode it has just cleared, whose number a moved
 * directory's `..` already holds — and its inode. */
static uint64_t lost_found_first(struct xfs *fs) {
    struct xfs_inode ip;
    if (xfs_path_lookup(fs, "/lost+found", &ip) == KERR_OK) {
        return ip.ino;
    }
    (void)create_in(fs, fs->rootino, "lost+found", 0040700);
    must(xfs_path_lookup(fs, "/lost+found", &ip), "/lost+found");
    must(xfs_chmod(fs, &ip, 0700u, NOW), "/lost+found 0700, as the repair makes it"); /* mkdir takes no mode */
    return ip.ino;
}

/* `/pair` with two 30000-byte files and a directory of forty names (a block
 * directory, unless the inodes are large enough to hold it) in `kids`. */
static uint64_t make_pair(struct xfs *fs, uint64_t kids[3]) {
    struct xfs_inode dir;
    uint64_t d = create_in(fs, fs->rootino, "pair", 0040755);
    for (uint32_t i = 0; i < 2u; i++) {
        char name[4] = {'k', (char)('0' + i), 0, 0};
        read_inode(fs, d, &dir);
        kids[i] = make_file(fs, &dir, name, 30000u, 4096u);
    }
    kids[2] = make_full_dir(fs, d, "kd", 40u);
    return d;
}

/* Every child of `/pair` but the one cleared with it is in `/lost+found`,
 * whole, and the moved directory's `..` names it. */
static void expect_pair_survived(struct xfs *fs, const uint64_t kids[3], uint64_t gone,
                                 uint64_t lf) {
    struct xfs_inode dir;
    uint64_t parent = 0;
    for (uint32_t i = 0; i < 3u; i++) {
        if (kids[i] != gone) {
            expect_found(fs, kids[i]);
        }
    }
    for (uint32_t i = 0; i < 2u; i++) {
        if (kids[i] == gone) {
            (void)expect_recovered(fs, gone, 30000u, true); /* its data, from the reverse map */
        } else {
            must_read_back(fs, kids[i], 30000u);
        }
    }
    if (kids[2] != gone) {
        read_inode(fs, kids[2], &dir);
        must(xfs_dir_lookup(fs, &dir, "..", 2u, &parent), "the moved directory's ..");
        expect(parent == lf, &(struct xfs_repair_report){0}, "the moved .. is not /lost+found");
    }
}

/* Two adjacent inodes of one chunk bad, as on the board (…929 and …930):
 * `/pair` and the inode after it, whatever that is — one of its children,
 * another file, or a free inode (rewritten as a free one). */
static void step_repairtwo(struct xfs *fs) {
    struct xfs_repair_report r;
    struct xfs_inode next;
    uint64_t pair[2], kids[3], lf = lost_found_first(fs);
    bool used, data;
    pair[0] = make_pair(fs, kids);
    pair[1] = pair[0] + 1u;
    if (pair[0] % XFS_INODES_PER_CHUNK == XFS_INODES_PER_CHUNK - 1u) {
        printf("xfs_writecheck: /pair ends its chunk; two adjacent inodes not tried\n");
        return;
    }
    used = xfs_inode_read(fs, pair[1], &next) == KERR_OK && next.mode != 0;
    data = used && (next.mode & 0170000u) == 0100000u && next.nblocks > 0; /* to be recovered */
    if (!damaged_and_flagged(fs, pair, 2u, "/pair")) {
        return;
    }
    repair_and_remount(fs, &r);
    expect(r.inodes_bad == (used ? 2u : 1u) && (used || r.free_inodes_reset == 1u) &&
               r.dotdot_fixed == (kids[2] != pair[1] ? 1u : 0u) &&
               r.files_recovered == (data ? 1u : 0u),
           &r, "two adjacent bad inodes");
    expect_pair_survived(fs, kids, pair[1], lf);
    printf("xfs_writecheck: two adjacent bad inodes (%s) cleared, survivors salvaged\n",
           used ? "both in use" : "the second free");
}

#define DB_LEN (4u * 1024u * 1024u - 1234u) /* not whole blocks: the rounding shows */

/* **The board's case, both inodes.** `/var/lib/binnacle2` and its
 * `binnacle.db` (4 MiB in many extents, made right after the directory, so
 * usually the next inode number — 929 and 930 on the board) both made bad:
 * the database comes back as `/lost+found/<ino>.recovered`, byte for byte up
 * to its size and rounded up to whole blocks, from the reverse map alone;
 * the directory's other files are salvaged as before. */
static void step_repairdbdir(struct xfs *fs) {
    static struct binnacle b;
    struct xfs_repair_report r;
    struct xfs_inode dir;
    uint64_t bad[2];
    uint32_t blocks;
    make_binnacle(fs, &b, "binnacle2", DB_LEN);
    bad[0] = b.dir;
    bad[1] = b.db;
    read_inode(fs, b.dir, &dir);
    blocks = dir.format == XFS_DINODE_FMT_LOCAL ? 0u : 1u;
    if (!damaged_and_flagged(fs, bad, 2u, "/var/lib/binnacle2")) {
        return;
    }
    repair_and_remount(fs, &r);
    expect(r.inodes_bad == 2u && r.files_recovered == 1u &&
               r.blocks_recovered == (DB_LEN + BS - 1u) / BS && r.dirs_salvaged == blocks &&
               r.entries_salvaged == blocks * (BINNACLE_SMALL + 3u) && r.entries_removed == 1u &&
               r.orphans_linked == BINNACLE_SMALL + 3u,
           &r, "the bad directory and its bad database");
    expect_binnacle_salvaged(fs, &b, true, DB_LEN);
    printf("xfs_writecheck: /var/lib/binnacle2 (inode %llu) and binnacle.db (inode %llu%s) "
           "bad: the database recovered whole, %u entries salvaged\n",
           (unsigned long long)b.dir, (unsigned long long)b.db,
           b.db == b.dir + 1u ? ", adjacent" : "", r.entries_salvaged);
}

/* Where the sparse file's three pieces are: 16 KiB at 0, 8 KiB at 1 MiB,
 * 5,000 bytes at 3 MiB — holes between. */
static const uint32_t sparse_at[3] = {0u, 1u << 20, 3u << 20};
static const uint32_t sparse_len[3] = {16384u, 8192u, 5000u};

static uint64_t make_sparse(struct xfs *fs, const char *name) {
    struct xfs_inode ip;
    uint64_t ino = create_in(fs, fs->rootino, name, 0100644);
    uint32_t put;
    for (uint32_t i = 0; i < 3u; i++) {
        read_inode(fs, ino, &ip);
        must(xfs_file_write(fs, &ip, sparse_at[i], payload, sparse_len[i], &put), "a sparse write");
    }
    return ino;
}

/* The three pieces read back, and the holes between them still holes. */
static void expect_sparse(struct xfs *fs, uint64_t ino, const char *what) {
    static const uint8_t zeroes[65536];
    struct xfs_inode ip;
    struct xfs_extent e;
    for (uint32_t i = 0; i < 3u; i++) {
        must_match(fs, ino, sparse_at[i], payload, sparse_len[i], what);
    }
    must_match(fs, ino, sparse_len[0], zeroes, sizeof zeroes, what);
    read_inode(fs, ino, &ip);
    expect(xfs_bmap(fs, &ip, (sparse_len[0] + 65536u) / BS, &e) == KERR_NOENT &&
               xfs_bmap(fs, &ip, (2u << 20) / BS, &e) == KERR_NOENT,
           &(struct xfs_repair_report){0}, "a hole of the sparse file was filled");
}

/* A sparse file made bad: recovered with its holes still holes. With
 * reflink it first shares its blocks with a clone, so the recovered file
 * takes over a share — the counts unchanged, the clone whole, both flagged
 * as sharing (which `xfs_repair -n` judges). */
static void step_repairsparse(struct xfs *fs) {
    struct xfs_repair_report r;
    struct xfs_inode a, b;
    uint64_t ino = make_sparse(fs, "sparse-db"), clone = 0, rec;
    if (fs->has_reflink) {
        clone = create_in(fs, fs->rootino, "sparse-clone", 0100644);
        read_inode(fs, ino, &a);
        read_inode(fs, clone, &b);
        must(xfs_reflink_clone(fs, &a, &b), "cloning the sparse file");
    }
    if (!damaged_and_flagged(fs, &ino, 1u, "/sparse-db")) {
        return;
    }
    repair_and_remount(fs, &r);
    expect(r.inodes_bad == 1u && r.files_recovered == 1u && r.blocks_recovered == 4u + 2u + 2u,
           &r, "the sparse file was not recovered as expected");
    rec = expect_recovered(fs, ino, (3u << 20) + 5000u, false);
    expect_sparse(fs, rec, "the recovered sparse file");
    read_inode(fs, rec, &a);
    expect(a.shares_blocks == (clone != 0), &r, "the recovered file's reflink flag");
    if (clone != 0) {
        expect_sparse(fs, clone, "the clone of the recovered file");
    }
    printf("xfs_writecheck: a sparse file recovered with its holes%s\n",
           clone != 0 ? ", sharing its blocks with a clone" : "");
}

/* ── repair at boot (R6): `xfs_boot_mount`, the sequence the kernel runs ── */

static uint32_t arena_allocs;

static void *test_arena_alloc(void *self, uint64_t bytes) {
    (void)self;
    arena_allocs++;
    return calloc(1, bytes);
}

static void test_arena_release(void *self, void *p) {
    (void)self;
    free(p);
}

static struct xfs_boot_mount boot_policy(enum xfs_boot_repair mode) {
    return (struct xfs_boot_mount){
        .mode = mode, .now_s = NOW,
        .arena = {.alloc = test_arena_alloc, .release = test_arena_release}};
}

/* Drops the cache and mounts as a boot would, under `b`; must succeed. */
static void boot_mount(struct xfs *fs, struct xfs_boot_mount *b) {
    static struct xfs again;
    struct bcache *c = fs->cache;
    if (xfs_writable(fs)) {
        must(xfs_flush(fs), "flush before a boot mount");
    }
    bcache_invalidate(c);
    again = (struct xfs){0};
    must(xfs_boot_mount(&again, c, b, "the test volume"), "a boot mount");
    *fs = again;
}

/* The superblock's NEEDSREPAIR, set or cleared straight on the image, as
 * a crash after R1's write would have left it. */
static void flag_on_disk(struct xfs *fs, bool on) {
    must(xfs_needsrepair_set(fs, on), "setting NEEDSREPAIR");
}

/* Group 1's superblock copy made wrong (or put back): a header the
 * repair must refuse to work over (R2). */
static void damage_secondary(struct xfs *fs, bool damage) {
    static uint8_t magic[4];
    uint64_t at = (uint64_t)fs->agblocks * fs->blocksize;
    if (damage) {
        if (pread(image_fd, magic, sizeof magic, (off_t)at) != (ssize_t)sizeof magic) {
            exit(1);
        }
    }
    if (pwrite(image_fd, damage ? (const uint8_t *)"XXXX" : magic, 4, (off_t)at) != 4) {
        exit(1);
    }
}

/* A boot mount under `mode`, its first arena `first` bytes (0: the default). */
static struct xfs_boot_mount boot_as(struct xfs *fs, enum xfs_boot_repair mode, uint64_t first) {
    struct xfs_boot_mount b = boot_policy(mode);
    b.arena_first = first;
    boot_mount(fs, &b);
    return b;
}

/* The live check (L2) of the volume a boot check left mounted: it must find
 * what that boot's own run found (`b->last`) and write nothing. */
static void expect_live_finds_what_the_boot_found(struct xfs *fs,
                                                  const struct xfs_boot_mount *b) {
    struct xfs_repair_report live;
    struct xfs_boot_mount lb = boot_policy(XFS_BOOT_REPAIR_CHECK);
    uint64_t before;
    int rc;
    if (xfs_writable(fs)) {
        must(xfs_flush(fs), "flush before the live check");
    }
    before = image_hash();
    rc = xfs_check_live(fs, &lb, "the test volume (live)", &live);
    expect(rc == b->last_rc && rc == KERR_UCLEAN && same_report(&b->last, &live), &live,
           "the live check did not find what the boot's check found");
    expect(image_hash() == before, &live, "the live check wrote to the image");
    live_checks++;
}

/* `off` and `check` on a flagged volume: read-only, the image byte for byte
 * as it was; `check` on an unflagged one finds the damage and stays writable. */
static void bootrepair_leaves_alone(struct xfs *fs) {
    struct xfs_repair_report r = {0};
    struct xfs_boot_mount b;
    uint64_t before;
    must(xfs_flush(fs), "flush");
    before = image_hash();
    b = boot_as(fs, XFS_BOOT_REPAIR_OFF, 0);
    expect(!xfs_writable(fs) && b.runs == 0u && image_hash() == before, &r, "off");
    b = boot_as(fs, XFS_BOOT_REPAIR_CHECK, 0);
    expect(!xfs_writable(fs) && b.runs == 1u && image_hash() == before && flagged_on_disk(), &r,
           "check on a flagged volume");
    expect_live_finds_what_the_boot_found(fs, &b);
    flag_on_disk(fs, false); /* the flag alone taken away: the damage stays */
    b = boot_as(fs, XFS_BOOT_REPAIR_CHECK, 0);
    expect(xfs_writable(fs) && b.runs == 1u, &r, "check on an unflagged damaged volume");
    expect_live_finds_what_the_boot_found(fs, &b);
    flag_on_disk(fs, true);
}

/* A repair that refuses (a damaged header): read-only, still flagged. The
 * default then repairs — its first arena too small, so the retry at the
 * asked size is what runs — and a forced repair of the sound result changes
 * nothing. */
static void bootrepair_refuses_then_repairs(struct xfs *fs, uint64_t ino) {
    struct xfs_repair_report r = {0};
    struct xfs_boot_mount b;
    damage_secondary(fs, true);
    b = boot_as(fs, XFS_BOOT_REPAIR_AUTO, 0);
    expect(!xfs_writable(fs) && b.runs == 1u && flagged_on_disk(), &r, "a refused repair");
    damage_secondary(fs, false);
    arena_allocs = 0;
    b = boot_as(fs, XFS_BOOT_REPAIR_AUTO, 4096u);
    expect(xfs_writable(fs) && !flagged_on_disk() && arena_allocs >= 2u, &r, "the default repair");
    (void)expect_recovered(fs, ino, 30000u, true);
    b = boot_as(fs, XFS_BOOT_REPAIR_FORCE, 0);
    expect(xfs_writable(fs) && b.runs == 1u, &r, "a forced repair of a sound volume");
}

/* Every policy over one damaged file, the way the board's boots will see
 * it, ending with the volume writable and the file's data in `/lost+found`. */
static void step_bootrepair(struct xfs *fs) {
    struct xfs_inode root;
    uint64_t ino;
    read_inode(fs, fs->rootino, &root);
    ino = make_file(fs, &root, "bootrepair", 30000u, 4096u);
    if (!damaged_and_flagged(fs, &ino, 1u, "/bootrepair")) {
        return;
    }
    bootrepair_leaves_alone(fs);
    bootrepair_refuses_then_repairs(fs, ino);
    printf("xfs_writecheck: boot repair: off, check (flagged, unflagged), refused, repaired "
           "after %u arena(s), forced on a sound volume\n", arena_allocs);
}

/* ── R5: damaged groups rebuilt ───────────────────────────────────────────
 *
 * The board's AG 4 failed its AGF and two of its inodes read as `81 c7 …`:
 * a region of the group was overwritten. Each step damages a group the way
 * that could have — headers, a tree block, inodes, the reverse map — with
 * the board's bytes, then: a check-only repair reports it and writes
 * nothing (the image hash), the repair rebuilds the group, a normal mount
 * works, a second check-only finds nothing, the files read back byte for
 * byte; `xfs_repair -n` judges the result. */

/* The bytes the board's damaged inodes read as, over `n` bytes. */
static void garble(uint8_t *at, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        at[i] = (uint8_t)(i % 2u == 0 ? 0x81u : 0xc7u) ^ (uint8_t)(i / 2u);
    }
}

static void damage_header(struct xfs *fs, uint32_t agno, uint32_t sector) {
    struct bbuf *b;
    uint8_t *at;
    must(xfs_group_header(fs, agno, sector, &b, &at), "reading a header to damage");
    garble(at, fs->sectsize);
    bcache_dirty(b);
    bcache_put(fs->cache, b);
}

static void damage_group_block(struct xfs *fs, uint32_t agno, uint32_t agbno) {
    struct bbuf *b;
    must(bcache_get(fs->cache, (uint64_t)agno * fs->agblocks + agbno, &b), "a block to damage");
    garble(b->data, fs->blocksize);
    bcache_dirty(b);
    bcache_put(fs->cache, b);
}

static uint32_t group_of_ino(const struct xfs *fs, uint64_t ino) {
    return (uint32_t)(ino >> (fs->agblklog + fs->inopblog));
}

/* A field of group `agno`'s AGF, read before it is damaged. */
static uint32_t agf_field(struct xfs *fs, uint32_t agno, uint32_t off) {
    struct bbuf *b;
    uint8_t *agf;
    uint32_t v;
    must(xfs_agf_get(fs, agno, &b, &agf), "reading an AGF");
    v = xfs_be32(agf + off);
    bcache_put(fs->cache, b);
    return v;
}

/* Every reverse-map block of the group garbled — the tree's, and any stale
 * one a scan could take for it. How many. */
static uint32_t damage_rmap_blocks(struct xfs *fs, uint32_t agno) {
    uint32_t len = agno + 1u < fs->agcount ? fs->agblocks
                                           : (uint32_t)(fs->dblocks - (uint64_t)agno * fs->agblocks);
    uint32_t n = 0;
    for (uint32_t agbno = 0; agbno < len; agbno++) {
        struct bbuf *b;
        bool rmap;
        must(bcache_get(fs->cache, (uint64_t)agno * fs->agblocks + agbno, &b), "a group block");
        rmap = xfs_be32(b->data) == XFS_RMAP_MAGIC && xfs_be32(b->data + XFS_BTREE_OWNER) == agno;
        bcache_put(fs->cache, b);
        if (rmap) {
            damage_group_block(fs, agno, agbno);
            n++;
        }
    }
    return n;
}

/* The damage on the device and out of the cache: a normal mount (nothing
 * has read the damage yet, so nothing flagged it). */
static void damage_done(struct xfs *fs) {
    must(xfs_flush(fs), "flush the damage");
    remount(fs, false, KERR_OK);
}

/* Check-only on the damaged image: `groups` damaged groups reported and
 * each would be rebuilt, and not a byte written. */
static void check_sees_groups(struct xfs *fs, uint32_t groups, struct xfs_repair_report *r) {
    uint64_t before;
    must(xfs_flush(fs), "flush before the check");
    before = image_hash();
    expect(run_check(fs, r) == KERR_UCLEAN && r->groups_damaged == groups &&
               r->groups_rebuilt == groups && r->header_faults > 0,
           r, "check-only did not report the damaged groups");
    must(xfs_flush(fs), "flush after the check");
    expect(image_hash() == before, r, "check-only wrote to a damaged image");
}

/* Repairs, remounts normally, and looks again (repair_and_remount), with
 * the groups rebuilt. */
static void rebuild_and_remount(struct xfs *fs, uint32_t groups, struct xfs_repair_report *r) {
    repair_and_remount(fs, r);
    expect(r->groups_damaged == groups && r->groups_rebuilt == groups, r,
           "the damaged groups were not all rebuilt");
}

/* A file grown 4 MiB at a time until its last block is in another group
 * than its inode (at most two groups' worth): data one group's inodes own
 * in the next. The group its tail is in; its own when it never left. */
static uint32_t make_spill(struct xfs *fs, uint64_t *ino, uint32_t *len) {
    struct xfs_inode ip;
    struct xfs_extent e;
    uint64_t limit = 2u * (uint64_t)fs->agblocks * fs->blocksize;
    uint32_t put, ag;
    *ino = create_in(fs, fs->rootino, "spill", 0100644);
    *len = 0;
    do {
        read_inode(fs, *ino, &ip);
        if (xfs_file_write(fs, &ip, *len, payload, sizeof payload, &put) != KERR_OK) {
            break; /* full: the file is what it is */
        }
        *len += put;
        read_inode(fs, *ino, &ip);
        must(xfs_bmap(fs, &ip, (*len - 1u) / fs->blocksize, &e), "the spill's last block");
        ag = xfs_fsb_ag(fs, e.startblock);
    } while (ag == group_of_ino(fs, *ino) && *len + sizeof payload <= limit);
    return ag;
}

/* The spill file read back: the payload over and over, a MiB at a time
 * (what `must_match` reads in one go). */
static void must_read_spill(struct xfs *fs, uint64_t ino, uint32_t len) {
    const uint32_t piece = 1u << 20;
    for (uint32_t off = 0; off < len; off += piece) {
        uint32_t n = len - off < piece ? len - off : piece;
        must_match(fs, ino, off, payload + off % sizeof payload, n, "the spill file");
    }
}

/* The binnacle files that were not damaged, still named and whole. */
static void expect_binnacle_whole(struct xfs *fs, const struct binnacle *b) {
    must_read_back(fs, b->db, DB_LEN);
    must_read_back(fs, b->wal, 100000u);
    must_read_back(fs, b->shm, 32768u);
    for (uint32_t i = 0; i < BINNACLE_SMALL; i++) {
        must_read_back(fs, b->small[i], 100u + i);
    }
}

/* AGF garbage in the group of a directory with a multi-extent database,
 * and in the group a file of another group spills into: both rebuilt. A
 * megabyte is kept free in the full group: a rebuild needs one free run for
 * its trees, and a group with none is refused (ROADMAP R5, Left). */
static void step_repairagf(struct xfs *fs) {
    static struct binnacle b;
    struct xfs_repair_report r;
    struct xfs_inode root;
    uint64_t spill;
    uint32_t spill_len, k, tail, groups;
    make_binnacle(fs, &b, "binnacle3", DB_LEN);
    k = group_of_ino(fs, b.dir);
    read_inode(fs, fs->rootino, &root);
    (void)make_file(fs, &root, "room", 1u << 20, 1u << 20);
    tail = make_spill(fs, &spill, &spill_len);
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "room", 4u, NOW), "unlink the room file"); /* a run the rebuild needs */
    groups = tail != k ? 2u : 1u;
    damage_header(fs, k, XFS_AGF_SECTOR);
    if (tail != k) {
        damage_header(fs, tail, XFS_AGF_SECTOR);
    }
    damage_done(fs);
    check_sees_groups(fs, groups, &r);
    rebuild_and_remount(fs, groups, &r);
    expect(r.inodes_bad == 0, &r, "an AGF rebuild found bad inodes");
    expect_binnacle_whole(fs, &b);
    must_read_spill(fs, spill, spill_len);
    read_inode(fs, fs->rootino, &root);
    must(xfs_unlink(fs, &root, "spill", 5u, NOW), "unlink the spill file"); /* its room, back */
    printf("xfs_writecheck: AGF of group %u%s garbage: rebuilt, %u records, every file whole\n",
           k, tail != k ? " and of the group the spill file reaches" : "", r.records_salvaged);
}

/* AGI garbage: the group's inode chunks found by scanning it. */
static void step_repairagi(struct xfs *fs) {
    static struct binnacle b;
    struct xfs_repair_report r;
    uint32_t k;
    make_binnacle(fs, &b, "binnacle4", DB_LEN);
    k = group_of_ino(fs, b.dir);
    damage_header(fs, k, XFS_AGI_SECTOR);
    damage_done(fs);
    check_sees_groups(fs, 1u, &r);
    expect(r.chunks_found > 0, &r, "no inode chunk found by scanning");
    rebuild_and_remount(fs, 1u, &r);
    expect(r.inodes_bad == 0 && r.chunks_found > 0, &r, "an AGI rebuild");
    expect_binnacle_whole(fs, &b);
    printf("xfs_writecheck: AGI of group %u garbage: %u chunks found by scanning, rebuilt\n", k,
           r.chunks_found);
}

/* **The board's likely state**: the group's AGF, AGI and AGFL, its by-block
 * tree's root, and two adjacent inodes — a directory and the database it
 * holds — all garbage. `rmap_too`: every reverse-map block of the group as
 * well. False when the filesystem has no reverse map (nothing to find a
 * dead file's blocks by: the step is not tried). */
static bool damage_board_group(struct xfs *fs, struct binnacle *b, const char *name, bool rmap_too,
                               uint32_t *k) {
    static uint8_t saved[2][2048];
    uint32_t bno_root;
    if (!fs->has_rmapbt) {
        printf("xfs_writecheck: no reverse map: %s not tried\n", name);
        return false;
    }
    make_binnacle(fs, b, name, DB_LEN);
    *k = group_of_ino(fs, b->dir);
    bno_root = agf_field(fs, *k, XFS_AGF_ROOTS);
    damage_inode(fs, b->dir, saved[0]);
    damage_inode(fs, b->db, saved[1]);
    damage_header(fs, *k, XFS_AGF_SECTOR);
    damage_header(fs, *k, XFS_AGI_SECTOR);
    damage_header(fs, *k, XFS_AGFL_SECTOR);
    damage_group_block(fs, *k, bno_root);
    if (rmap_too) {
        printf("xfs_writecheck: %u reverse-map blocks of group %u garbled\n",
               damage_rmap_blocks(fs, *k), *k);
    }
    damage_done(fs);
    return true;
}

static void step_repairagboth(struct xfs *fs) {
    static struct binnacle b;
    struct xfs_repair_report r;
    struct xfs_inode dir;
    uint32_t k, blocks;
    if (!damage_board_group(fs, &b, "binnacle5", false, &k)) {
        return;
    }
    check_sees_groups(fs, 1u, &r);
    rebuild_and_remount(fs, 1u, &r);
    must(xfs_path_lookup(fs, "/lost+found", &dir), "/lost+found");
    blocks = r.dirs_salvaged;
    expect(r.inodes_bad == 2u && r.files_recovered == 1u && r.records_salvaged > 0 &&
               r.blocks_recovered == (DB_LEN + BS - 1u) / BS && r.entries_removed == 1u &&
               r.entries_salvaged == blocks * (BINNACLE_SMALL + 3u),
           &r, "the board's group: headers, a tree root and the two inodes");
    expect_binnacle_salvaged(fs, &b, true, DB_LEN);
    printf("xfs_writecheck: group %u's headers, by-block root and /var/lib/binnacle5 + its db "
           "garbage: rebuilt, the database recovered whole from %u salvaged records\n", k,
           r.records_salvaged);
}

/* The same with the group's reverse map gone too: nothing says where the
 * dead database's blocks were, so it is reported unfound and nothing is
 * invented; the directory's children are still found (they are sound) and
 * land in /lost+found by number. */
static void step_repairagrmap(struct xfs *fs) {
    static struct binnacle b;
    struct xfs_repair_report r;
    uint32_t k;
    if (!damage_board_group(fs, &b, "binnacle6", true, &k)) {
        return;
    }
    check_sees_groups(fs, 1u, &r);
    rebuild_and_remount(fs, 1u, &r);
    expect(r.files_recovered == 0 && r.inodes_unfound == 2u && r.entries_removed == 1u &&
               r.orphans_linked == BINNACLE_SMALL + 3u,
           &r, "the board's group with its reverse map gone");
    expect_found(fs, b.wal);
    must_read_back(fs, b.wal, 100000u);
    for (uint32_t i = 0; i < BINNACLE_SMALL; i++) {
        expect_found(fs, b.small[i]);
        must_read_back(fs, b.small[i], 100u + i);
    }
    printf("xfs_writecheck: group %u with its reverse map gone: rebuilt; the dead directory and "
           "database reported unfound, %u survivors in /lost+found\n", k, r.orphans_linked);
}

static const struct step steps[] = {
    {"fsynccut", step_fsynccut}, {"files", step_files},     {"dir", step_dir},       {"many", step_many},
    {"truncate", step_truncate}, {"unlink", step_unlink}, {"attr", step_attr},
    {"rename", step_rename},   {"symlink", step_symlink}, {"attrfile", step_attrfile},
    {"fill", step_fill},       {"drain", step_drain},     {"wrap", step_wrap},
    {"fragment", step_fragment}, {"btreefile", step_btreefile},
    {"defragment", step_defragment}, {"replay", step_replay},
    {"fixture", step_fixture},  {"unlinkproto", step_unlinkproto},
    {"inodes", step_inodes},    {"noinodes", step_noinodes},
    {"reflink", step_reflink},  {"holes", step_holes},     {"boardgrow", step_boardgrow},
    {"trim", step_trim},        {"eofzero", step_eofzero},  {"realtime", step_realtime},
    {"uncommitted", step_uncommitted}, {"commitcrash", step_commitcrash}, {"txnbatch", step_txnbatch}, {"txncut", step_txncut}, {"leavedirty", step_leavedirty}, {"bigfork", step_bigfork}, {"tallfork", step_tallfork}, {"manyattrs", step_manyattrs},
    {"linuxlog", step_linuxlog}, {"efi", step_efi},
    {"bigdir", step_bigdir}, {"rmdir", step_rmdir}, {"sfchurn", step_sfchurn}, {"renamegrow", step_renamegrow}, {"renamereplace", step_renamereplace},
    {"repairclean", step_repairclean}, {"repairflag", step_repairflag},
    {"repairbadinode", step_repairbadinode}, {"repairbaddir", step_repairbaddir},
    {"repairbadsfdir", step_repairbadsfdir}, {"repairtwo", step_repairtwo},
    {"repairdbdir", step_repairdbdir}, {"repairsparse", step_repairsparse},
    {"repairagf", step_repairagf}, {"repairagi", step_repairagi},
    {"repairagboth", step_repairagboth}, {"repairagrmap", step_repairagrmap},
    {"bootrepair", step_bootrepair},
};

/* Runs the named steps, or every one when none is named. */
static void exercise(struct xfs *fs, int argc, char **argv) {
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        bool wanted = argc <= 2;
        for (int a = 2; a < argc; a++) {
            wanted = wanted || strcmp(argv[a], steps[i].name) == 0;
        }
        if (wanted) {
            steps[i].run(fs);
        }
    }
}

int main(int argc, char **argv) {
    static struct blockdev dev;
    static struct bcache cache;
    static struct xfs fs;
    if (argc < 2) {
        fprintf(stderr, "usage: %s <image> [step...]\n", argv[0]);
        return 2;
    }
    console_attach(&console);
    image_fd = open(argv[1], O_RDWR);
    struct stat st;
    if (image_fd < 0 || fstat(image_fd, &st) != 0) {
        perror(argv[1]);
        return 2;
    }
    for (uint32_t i = 0; i < sizeof payload; i++) {
        payload[i] = (uint8_t)(i * 31u + 7u);
    }
    dev = (struct blockdev){.read = img_read, .write = img_write, .flush = img_flush,
                            .discard = img_discard, .block_size = BS,
                            .blocks = (uint64_t)st.st_size / BS};
    must(bcache_init(&cache, &dev, cache_mem, SLOTS), "bcache_init");
    must(xfs_mount(&fs, &cache), "mount");
    if (!xfs_writable(&fs)) {
        fprintf(stderr, "xfs_writecheck: the filesystem mounted read-only\n");
        return 1;
    }
    attach_realtime(&fs);
    exercise(&fs, argc, argv);
    must(xfs_flush(&fs), "flush");
    if (live_repairs != 0u) {
        printf("xfs_writecheck: %u repair(s) made live, the volume held shared\n", live_repairs);
    }
    if (live_checks != 0u) {
        printf("xfs_writecheck: %u live check(s) found what the boot check found\n", live_checks);
    }
    printf("xfs_writecheck: every write succeeded\n");
    return 0;
}
