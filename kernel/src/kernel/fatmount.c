/* A FAT volume behind the kernel's path-based filesystem calls (fatmount.h). */
#include "kernel/fatmount.h"

#include "core/errno.h"
#include "core/rwlock.h"
#include "kernel/irqwait.h"
#include "kernel/mem.h"
#include "kernel/wallclock.h"

#define FAT_DIR_MODE  0040755u
#define FAT_FILE_MODE 0100644u

static uint32_t length(const char *s) {
    uint32_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int lookup(struct fat *fs, const char *within, struct fat_node *out) {
    return fat_path_lookup(fs, within[0] == '\0' ? "/" : within, out);
}

/* The directory holding the last component of `path`, and that component.
 * `path` is volume-relative; the parent is looked up from its own prefix. */
static int split(struct fat *fs, const char *path, struct fat_node *parent, const char **leaf,
                 uint32_t *leaf_len) {
    static char dir[256];
    uint32_t n = length(path), slash = 0;
    while (n > 1u && path[n - 1u] == '/') {
        n--;
    }
    for (uint32_t i = 0; i < n; i++) {
        slash = path[i] == '/' ? i : slash;
    }
    if (slash >= sizeof dir) {
        return KERR_NAMETOOLONG;
    }
    for (uint32_t i = 0; i < slash; i++) {
        dir[i] = path[i];
    }
    dir[slash] = '\0';
    *leaf = path + slash + (path[slash] == '/' ? 1u : 0u);
    *leaf_len = n - (uint32_t)(*leaf - path);
    return *leaf_len == 0 ? KERR_INVAL : lookup(fs, dir, parent);
}

static int fatmount_stat_full(struct fat *fs, const char *within, uint32_t *mode, uint64_t *size,
                       uint32_t *nlink) {
    struct fat_node n;
    int rc = lookup(fs, within, &n);
    if (rc != KERR_OK) {
        return rc;
    }
    *mode = n.dir ? FAT_DIR_MODE : FAT_FILE_MODE;
    *size = n.size;
    *nlink = n.dir ? 2u : 1u;
    return KERR_OK;
}

/* What a listing hands on: the caller's callback, in XFS's entry shape. */
struct relay {
    xfs_dirent_fn fn;
    void *self;
};

/* An entry's number: where its directory entry is, which no two entries
 * share — FAT has no inode numbers, and a listing that gave every entry the
 * same one would make a program take them all for one file. */
static int relay_one(void *self, const struct fat_dirent *e) {
    const struct relay *r = self;
    struct xfs_dirent d = {.ino = e->node.entry == 0 ? 1u : e->node.entry / 32u,
                           .name = e->name, .name_len = length(e->name),
                           .type = e->node.dir ? XFS_DIR3_FT_DIR : XFS_DIR3_FT_REG};
    return r->fn(r->self, &d);
}

static int fatmount_list(struct fat *fs, const char *within, xfs_dirent_fn fn, void *self) {
    struct fat_node dir;
    struct relay r = {fn, self};
    int rc = lookup(fs, within, &dir);
    return rc != KERR_OK ? rc : (dir.dir ? fat_list(fs, &dir, relay_one, &r) : KERR_NOTDIR);
}

static int fatmount_read_file(struct fat *fs, const char *within, uint32_t limit, uint8_t **out,
                       uint32_t *size) {
    struct fat_node n;
    uint32_t got = 0;
    uint8_t *buf;
    int rc = lookup(fs, within, &n);
    if (rc != KERR_OK || n.dir || n.size > limit) {
        return rc != KERR_OK ? rc : (n.dir ? KERR_ISDIR : KERR_FBIG);
    }
    buf = kzalloc(n.size == 0 ? 1u : n.size);
    if (buf == NULL) {
        return KERR_NOMEM;
    }
    rc = fat_read(fs, &n, 0, buf, n.size, &got);
    if (rc != KERR_OK || got != n.size) {
        kfree(buf);
        return rc != KERR_OK ? rc : KERR_IO;
    }
    *out = buf;
    *size = n.size;
    return KERR_OK;
}

static int fatmount_write_at(struct fat *fs, const char *dir, const char *leaf, uint64_t off,
                      const void *bytes, uint32_t len, uint64_t now_s) {
    struct fat_node parent, file;
    uint32_t put = 0;
    int rc = lookup(fs, dir, &parent);
    if (rc != KERR_OK) {
        return rc;
    }
    fs->now_s = now_s;
    rc = fat_lookup(fs, &parent, leaf, length(leaf), &file);
    if (rc == KERR_NOENT) {
        rc = fat_create(fs, &parent, leaf, length(leaf), false, now_s, &file);
    }
    rc = rc != KERR_OK || file.dir ? (rc != KERR_OK ? rc : KERR_ISDIR) : KERR_OK;
    rc = rc != KERR_OK || len == 0 ? rc : fat_write(fs, &file, off, bytes, len, &put);
    if (rc == KERR_OK && fs->flush_later) {
        fs->owes_a_flush = true; /* at the next second, a sync, an fsync, an unmount or Safely remove */
        return KERR_OK;
    }
    return rc != KERR_OK ? rc : fat_flush(fs);
}

static int fatmount_mkdir_p(struct fat *fs, const char *within, uint64_t now_s) {
    struct fat_node at;
    uint32_t i = 0;
    int rc = fat_root(fs, &at);
    while (rc == KERR_OK && within[i] != '\0') {
        uint32_t start, len = 0;
        struct fat_node next;
        while (within[i] == '/') {
            i++;
        }
        for (start = i; within[i] != '\0' && within[i] != '/'; i++) {
            len++;
        }
        if (len == 0) {
            break;
        }
        rc = fat_lookup(fs, &at, within + start, len, &next);
        if (rc == KERR_NOENT) {
            rc = fat_create(fs, &at, within + start, len, true, now_s, &next);
        }
        rc = rc == KERR_OK && !next.dir ? KERR_NOTDIR : rc;
        at = next;
    }
    return rc != KERR_OK ? rc : fat_flush(fs);
}

static int fatmount_unlink_path(struct fat *fs, const char *within) {
    struct fat_node parent;
    const char *leaf = NULL;
    uint32_t len = 0;
    int rc = split(fs, within, &parent, &leaf, &len);
    rc = rc != KERR_OK ? rc : fat_unlink(fs, &parent, leaf, len);
    return rc != KERR_OK ? rc : fat_flush(fs);
}

static int fatmount_rename_path(struct fat *fs, const char *from, const char *to, uint64_t now_s) {
    static struct fat_node from_dir, to_dir; /* static: one rename at a time, and two nodes */
    const char *a = NULL, *b = NULL;
    uint32_t alen = 0, blen = 0;
    int rc = split(fs, from, &from_dir, &a, &alen);
    rc = rc != KERR_OK ? rc : split(fs, to, &to_dir, &b, &blen);
    rc = rc != KERR_OK ? rc : fat_rename(fs, &from_dir, a, alen, &to_dir, b, blen, now_s);
    return rc != KERR_OK ? rc : fat_flush(fs);
}

static int fatmount_truncate_path(struct fat *fs, const char *within, uint64_t size, uint64_t now_s) {
    struct fat_node n;
    int rc = size > 0xffffffffu ? KERR_FBIG : lookup(fs, within, &n);
    rc = rc != KERR_OK ? rc : fat_truncate(fs, &n, (uint32_t)size, now_s);
    return rc != KERR_OK ? rc : fat_flush(fs);
}

static int fatmount_counters(struct fat *fs, struct xfs_counters *out) {
    *out = (struct xfs_counters){.blocks = fs->clusters, .free_blocks = fs->free_clusters,
                                 .inodes = 0, .free_inodes = 0, .blocksize = fs->cluster};
    return KERR_OK;
}

/* ── one lock for every FAT volume ────────────────────────────────────────
 *
 * A FAT driver that waits for its device (the SD card, by interrupt) lets the
 * kernel lock go, so a second operation could enter the filesystem half-way
 * through the first — the defect XFS had (ROADMAP §0). FAT's core keeps its
 * long-name buffer, its directory entry and its name units in module statics
 * (`core/fat/fat_dir.c`, `fat_create.c`), shared by every FAT volume and used
 * by reads, so the lock is **one, exclusive, for all FAT volumes**: every vfs
 * operation below, the mount and the flush take it. Made at first use, on the
 * boot hart before any thread. */
static struct rwlock fat_lock;
static bool fat_lock_ready;

static void fat_enter(void) {
    if (!fat_lock_ready) {
        rwlock_init(&fat_lock, irqwait_sleep_port());
        fat_lock_ready = true;
    }
    rwlock_take_exclusive(&fat_lock);
}

static void fat_leave(void) {
    rwlock_give_exclusive(&fat_lock);
}

int fatmount_mount(struct fat *fs, struct bcache *cache) {
    int rc;
    fat_enter();
    rc = fat_mount(fs, cache);
    fat_leave();
    return rc;
}

int fatmount_flush(struct fat *fs) {
    int rc;
    fat_enter();
    fs->owes_a_flush = false; /* before: a write that comes meanwhile owes again */
    rc = fat_flush(fs);
    fat_leave();
    return rc;
}

int fatmount_flush_owed(struct fat *fs) {
    return fs->owes_a_flush ? fatmount_flush(fs) : KERR_OK;
}

int fatmount_check(struct fat *fs, bool fix, struct fat_check_report *r,
                   void (*progress)(void *self, uint32_t permille, const char *what), void *self) {
    struct fat_check_opts o = {.fix = fix, .arena_bytes = fat_check_arena(fs), .progress = progress, .self = self};
    int rc;
    o.arena = kmalloc(o.arena_bytes);
    if (o.arena == NULL) {
        return KERR_NOMEM;
    }
    fat_enter();
    fs->owes_a_flush = false; /* a repair ends in a flush of its own */
    rc = fat_check(fs, &o, r);
    fat_leave();
    kfree(o.arena);
    return rc;
}

void fatmount_flush_later(struct fat *fs, bool later) {
    fs->flush_later = later;
}

/* ── as a vfs filesystem: each operation under the lock ────────────────── */

static int fat_stat_op(void *self, const char *in, uint32_t *mode, uint64_t *size,
                       uint32_t *nlink) {
    int rc;
    fat_enter();
    rc = fatmount_stat_full(self, in, mode, size, nlink);
    fat_leave();
    return rc;
}

/* Every file on FAT is root's: it has no owners to report. */
static int fat_owner_op(void *self, const char *in, uint32_t *uid, uint32_t *gid) {
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    int rc = fat_stat_op(self, in, &mode, &size, &nlink);
    if (rc == KERR_OK) {
        *uid = 0;
        *gid = 0;
    }
    return rc;
}

/* `fn` runs with the lock held: it must not enter a filesystem. */
static int fat_list_op(void *self, const char *in, xfs_dirent_fn fn, void *ctx) {
    int rc;
    fat_enter();
    rc = fatmount_list(self, in, fn, ctx);
    fat_leave();
    return rc;
}

static int fat_read_op(void *self, const char *in, uint32_t limit, uint8_t **out,
                       uint32_t *size) {
    int rc;
    fat_enter();
    rc = fatmount_read_file(self, in, limit, out, size);
    fat_leave();
    return rc;
}

/* A range of a file, read where it lies: a stick's files are pictures and
 * films, not the boot partition's few small ones, and reading the whole file
 * for each range could not open one above the whole-file limit at all. */
static int fat_read_at_op(void *self, const char *in, uint64_t off, void *buf, uint32_t len, uint32_t *got) {
    struct fat_node n;
    int rc;
    fat_enter();
    *got = 0;
    rc = lookup(self, in, &n);
    rc = rc != KERR_OK ? rc : fat_read(self, &n, off, buf, len, got);
    fat_leave();
    return rc;
}

static int fat_write_op(void *self, const char *dir, const char *leaf, uint64_t off,
                        const void *bytes, uint32_t len) {
    int rc;
    fat_enter();
    rc = fatmount_write_at(self, dir, leaf, off, bytes, len, wallclock_seconds());
    fat_leave();
    return rc;
}

static int fat_mkdir_op(void *self, const char *in) {
    int rc;
    fat_enter();
    rc = fatmount_mkdir_p(self, in, wallclock_seconds());
    fat_leave();
    return rc;
}

static int fat_unlink_op(void *self, const char *in) {
    int rc;
    fat_enter();
    rc = fatmount_unlink_path(self, in);
    fat_leave();
    return rc;
}

static int fat_truncate_op(void *self, const char *in, uint64_t size) {
    int rc;
    fat_enter();
    rc = fatmount_truncate_path(self, in, size, wallclock_seconds());
    fat_leave();
    return rc;
}

static int fat_rename_op(void *self, const char *from, const char *to) {
    int rc;
    fat_enter();
    rc = fatmount_rename_path(self, from, to, wallclock_seconds());
    fat_leave();
    return rc;
}

static int fat_counters_op(void *self, struct xfs_counters *out) {
    int rc;
    fat_enter();
    rc = fatmount_counters(self, out);
    fat_leave();
    return rc;
}

/* FAT keeps the last write's DOS date and time; it stands for all three
 * (the access date has no time of day, and there is no change time). */
static int fat_times_op(void *self, const char *in, uint64_t *atime, uint64_t *mtime,
                        uint64_t *ctime) {
    struct fat_node n;
    int rc;
    fat_enter();
    rc = lookup(self, in, &n);
    fat_leave();
    if (rc == KERR_OK) {
        *mtime = fat_unix_time(n.mtime, n.mdate);
        *atime = *mtime;
        *ctime = *mtime;
    }
    return rc;
}

const struct vfs_ops fatmount_vfs_ops = {
    .name = "vfat",
    .stat_full = fat_stat_op,
    .owner = fat_owner_op,
    .list = fat_list_op,
    .read_file = fat_read_op,
    .read_at = fat_read_at_op,
    .write_at = fat_write_op,
    .mkdir_p = fat_mkdir_op,
    .unlink = fat_unlink_op,
    .truncate = fat_truncate_op,
    .rename = fat_rename_op,
    .counters = fat_counters_op,
    .times = fat_times_op,
};
