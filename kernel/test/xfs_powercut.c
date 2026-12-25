/* A power cut after any device write leaves a filesystem (plan K6.4).
 *
 *   xfs_powercut <image> load <checkpoint every N operations; 0: never> [rounds]
 *   xfs_powercut <image> check
 *
 * `load` runs a fixed sequence of operations: files and directories made,
 * written, renamed (also over another file), linked, cut and removed, `rounds`
 * times over (the sequence leaves nothing behind): enough rounds on a small
 * log and the log wraps, which is where a record of the lap before lies
 * waiting to be taken for one of this lap. With
 * XFS_POWERCUT_AFTER=<blocks> in the environment the device takes that many
 * blocks and the program then ends on the spot, in the middle of whatever
 * write it was in: the power went. Without it the sequence runs to its end
 * and the number of blocks written is printed, which is how many places the
 * power can go.
 *
 * `check` mounts what is left (the mount replays the log), and asks one
 * thing: **is the tree what it was after some whole number of the
 * operations?** Not half of one, not one without the one before it. It
 * prints that number. The script then has `xfs_repair -n` judge the image.
 * (What files hold is not asked: contents are in no log. Their lengths are.)
 */
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs.h"

#define BS 4096u
#define SLOTS 64u
#define NOW 1761609600u

static int image_fd = -1;
static uint64_t blocks_written, cut_after; /* cut_after 0: the power stays on */
static uint8_t cache_mem[SLOTS * BS];
static uint8_t payload[128u * 1024u];

static int img_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    return pread(image_fd, buf, (size_t)count * BS, (off_t)(lba * BS)) == (ssize_t)((size_t)count * BS)
               ? KERR_OK : KERR_IO;
}

/* A block at a time, so that the power can go in the middle of a run. */
static int img_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    for (uint32_t i = 0; i < count; i++) {
        if (cut_after != 0 && blocks_written == cut_after) {
            _exit(0); /* the power went */
        }
        if (pwrite(image_fd, (const uint8_t *)buf + (size_t)i * BS, BS, (off_t)((lba + i) * BS)) != (ssize_t)BS) {
            return KERR_IO;
        }
        blocks_written++;
    }
    return KERR_OK;
}

static int img_flush(void *self) {
    (void)self;
    return KERR_OK;
}

static void to_stderr(void *self, const char *buf, size_t len) {
    (void)self;
    (void)fwrite(buf, 1, len, stderr);
}

static const struct console_port console = {.write = to_stderr, .self = NULL};

static void must(int rc, const char *what) {
    if (rc != KERR_OK) {
        fprintf(stderr, "xfs_powercut: %s: rc %d\n", what, rc);
        exit(1);
    }
}

/* ── the operations ─────────────────────────────────────────────────── */

/* 'd' mkdir, 'c' create, 'w' write up to `size` bytes, 't' truncate to
 * `size`, 'r' rename to (dir2, name2), 'l' link as (dir2, name2), 'u' unlink,
 * 'D' rmdir. `dir` 0 is the root, 1 is /sub. */
struct op {
    char kind;
    int dir;
    const char *name;
    int dir2;
    const char *name2;
    uint32_t size;
};

static const struct op ops[] = {
    {'d', 0, "sub", 0, NULL, 0},       {'c', 0, "a", 0, NULL, 0},        {'w', 0, "a", 0, NULL, 5000},
    {'c', 0, "b", 0, NULL, 0},         {'w', 0, "b", 0, NULL, 70000},    {'c', 1, "x", 0, NULL, 0},
    {'w', 1, "x", 0, NULL, 300},       {'r', 0, "a", 1, "a2", 0},        {'t', 0, "b", 0, NULL, 1000},
    {'c', 0, "c", 0, NULL, 0},         {'w', 0, "c", 0, NULL, 12000},    {'r', 0, "c", 0, "b", 0},
    {'u', 1, "x", 0, NULL, 0},         {'l', 1, "a2", 0, "alink", 0},    {'c', 1, "y", 0, NULL, 0},
    {'w', 1, "y", 0, NULL, 9000},      {'u', 1, "a2", 0, NULL, 0},       {'w', 0, "alink", 0, NULL, 20000},
    {'c', 0, "n0", 0, NULL, 0},        {'w', 0, "n0", 0, NULL, 900},     {'c', 0, "n1", 0, NULL, 0},
    {'w', 0, "n1", 0, NULL, 40000},    {'c', 0, "n2", 0, NULL, 0},       {'c', 1, "n3", 0, NULL, 0},
    {'w', 1, "n3", 0, NULL, 4096},     {'u', 0, "n0", 0, NULL, 0},       {'t', 0, "n1", 0, NULL, 10},
    {'r', 1, "n3", 0, "n2", 0},        {'t', 0, "alink", 0, NULL, 0},    {'u', 0, "b", 0, NULL, 0},
    {'u', 1, "y", 0, NULL, 0},         {'u', 0, "alink", 0, NULL, 0},    {'D', 0, "sub", 0, NULL, 0},
    {'u', 0, "n1", 0, NULL, 0},        {'u', 0, "n2", 0, NULL, 0},
};
#define NOPS (sizeof ops / sizeof ops[0])

static void path_of(int dir, const char *name, char *out, size_t room) {
    snprintf(out, room, "%s/%s", dir == 0 ? "" : "/sub", name);
}

static void dir_inode(struct xfs *fs, int dir, struct xfs_inode *out) {
    must(xfs_path_lookup(fs, dir == 0 ? "/" : "/sub", out), "the directory of an operation");
}

static void do_op(struct xfs *fs, const struct op *o) {
    struct xfs_inode dir, dir2, ip;
    char path[64];
    uint64_t ino = 0;
    uint32_t len = (uint32_t)strlen(o->name), put = 0;
    dir_inode(fs, o->dir, &dir);
    path_of(o->dir, o->name, path, sizeof path);
    switch (o->kind) {
    case 'd': must(xfs_mkdir(fs, &dir, o->name, len, NOW, &ino), "mkdir"); break;
    case 'c': must(xfs_create(fs, &dir, o->name, len, 0100644, NOW, &ino), "create"); break;
    case 'u': must(xfs_unlink(fs, &dir, o->name, len, NOW), "unlink"); break;
    case 'D': must(xfs_rmdir(fs, &dir, o->name, len, NOW), "rmdir"); break;
    case 'w':
        must(xfs_path_lookup(fs, path, &ip), "the file to write");
        must(xfs_file_write(fs, &ip, 0, payload, o->size, &put), "write");
        break;
    case 't':
        must(xfs_path_lookup(fs, path, &ip), "the file to cut");
        must(xfs_truncate(fs, &ip, o->size, NOW), "truncate");
        break;
    case 'r':
        dir_inode(fs, o->dir2, &dir2);
        must(xfs_rename(fs, &dir, o->name, len, &dir2, o->name2, (uint32_t)strlen(o->name2), NOW), "rename");
        break;
    default: /* 'l' */
        must(xfs_path_lookup(fs, path, &ip), "the file to link");
        dir_inode(fs, o->dir2, &dir2);
        must(xfs_link(fs, &dir2, o->name2, (uint32_t)strlen(o->name2), ip.ino, NOW), "link");
        break;
    }
}

/* ── the model: what the tree is after the first k operations ──────── */

#define NAMES_MAX 32
struct named {
    int dir;
    const char *name;
    int file; /* which file's inode: names made by a link share one; -1: a directory */
};

struct model {
    struct named name[NAMES_MAX];
    int n;
    uint64_t size[NAMES_MAX]; /* by file */
    int files;
};

static int find(const struct model *m, int dir, const char *name) {
    for (int i = 0; i < m->n; i++) {
        if (m->name[i].dir == dir && strcmp(m->name[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void drop(struct model *m, int i) {
    if (i >= 0) {
        m->name[i] = m->name[--m->n];
    }
}

static void model_op(struct model *m, const struct op *o) {
    int at = find(m, o->dir, o->name);
    switch (o->kind) {
    case 'd': m->name[m->n++] = (struct named){o->dir, o->name, -1}; break;
    case 'c':
        m->size[m->files] = 0;
        m->name[m->n++] = (struct named){o->dir, o->name, m->files++};
        break;
    case 'u':
    case 'D': drop(m, at); break;
    case 'w': m->size[m->name[at].file] = o->size > m->size[m->name[at].file] ? o->size : m->size[m->name[at].file]; break;
    case 't': m->size[m->name[at].file] = o->size; break;
    case 'r': {
        int file = m->name[at].file;
        drop(m, find(m, o->dir2, o->name2));
        at = find(m, o->dir, o->name);
        m->name[at] = (struct named){o->dir2, o->name2, file};
        break;
    }
    default: m->name[m->n++] = (struct named){o->dir2, o->name2, m->name[at].file}; break;
    }
}

/* The sequence leaves the tree as empty as it found it, so it can be run
 * again and again: `k` operations of that are whole rounds and the first
 * `k % NOPS` of one more. */
static void model_after(struct model *m, uint32_t k) {
    memset(m, 0, sizeof *m);
    for (uint32_t i = 0; i < k % NOPS; i++) {
        model_op(m, &ops[i]);
    }
}

/* Whether one name any operation mentions is in the tree as the model has it. */
static bool name_agrees(struct xfs *fs, const struct model *m, int dir, const char *name) {
    struct xfs_inode ip;
    char path[64];
    int at = find(m, dir, name), rc;
    path_of(dir, name, path, sizeof path);
    rc = xfs_path_lookup(fs, path, &ip);
    if (at < 0) {
        return rc == KERR_NOENT || rc == KERR_NOTDIR;
    }
    if (rc != KERR_OK) {
        return false;
    }
    return m->name[at].file < 0 ? xfs_is_dir(&ip) : (xfs_is_reg(&ip) && ip.size == m->size[m->name[at].file]);
}

static bool tree_is(struct xfs *fs, uint32_t k) {
    struct model m;
    model_after(&m, k);
    for (uint32_t i = 0; i < NOPS; i++) {
        if (!name_agrees(fs, &m, ops[i].dir, ops[i].name) ||
            (ops[i].name2 != NULL && !name_agrees(fs, &m, ops[i].dir2, ops[i].name2))) {
            return false;
        }
    }
    return true;
}

static int check(struct xfs *fs) {
    for (uint32_t k = NOPS; k-- > 0;) { /* within a round: which round the power went in cannot be told */
        if (tree_is(fs, k)) {
            printf("xfs_powercut: the tree is as after %u of a round's %u operations\n", k, (unsigned)NOPS);
            return 0;
        }
    }
    fprintf(stderr, "xfs_powercut: the tree is as after NO whole number of the operations\n");
    return 1;
}

static void load(struct xfs *fs, uint32_t every, uint32_t rounds) {
    for (uint32_t i = 0; i < NOPS * rounds; i++) {
        do_op(fs, &ops[i % NOPS]);
        if (every != 0 && (i + 1u) % every == 0) {
            must(xfs_flush(fs), "a checkpoint between operations");
        }
    }
}

int main(int argc, char **argv) {
    static struct blockdev dev;
    static struct bcache cache;
    static struct xfs fs;
    struct stat st;
    const char *cut = getenv("XFS_POWERCUT_AFTER");
    int rc = 0;
    if (argc < 3 || (image_fd = open(argv[1], O_RDWR)) < 0 || fstat(image_fd, &st) != 0) {
        fprintf(stderr, "usage: %s <image> load <checkpoint every>|check\n", argv[0]);
        return 2;
    }
    console_attach(&console);
    for (uint32_t i = 0; i < sizeof payload; i++) {
        payload[i] = (uint8_t)(i * 31u + 7u);
    }
    dev = (struct blockdev){.read = img_read, .write = img_write, .flush = img_flush, .block_size = BS,
                            .blocks = (uint64_t)st.st_size / BS};
    must(bcache_init(&cache, &dev, cache_mem, SLOTS), "bcache_init");
    must(xfs_mount(&fs, &cache), "mount");
    must(xfs_writable(&fs) ? KERR_OK : KERR_ROFS, "a writable mount");
    if (strcmp(argv[2], "load") == 0) {
        blocks_written = 0; /* the mount's own writes are before the load */
        cut_after = cut != NULL ? strtoull(cut, NULL, 10) : 0;
        load(&fs, argc > 3 ? (uint32_t)atoi(argv[3]) : 0, argc > 4 ? (uint32_t)atoi(argv[4]) : 1u);
        must(xfs_flush(&fs), "the last checkpoint");
        printf("blocks written: %llu\n", (unsigned long long)blocks_written);
    } else {
        rc = check(&fs);
        must(xfs_flush(&fs), "a checkpoint after the check");
    }
    return rc;
}
