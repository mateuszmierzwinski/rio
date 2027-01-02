#include "kernel/fschange.h"
#include "kernel/kcost.h"
#include "kernel/statcache.h"
/* What a file is, and whether a program may use it: `newfstatat`, `fstat`,
 * `statx`, `faccessat`, `utimensat` (plan B2.6).
 *
 * Every one of them answers from `struct file_stat`, filled in one place for
 * a path (`describe_path`) and one for a descriptor (`describe_fd`). They
 * used to ask separately and disagreed: `fstat` of a directory or a pipe was
 * EBADF, and no `stat` said who owns a file. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/access.h"
#include "core/errno.h"
#include "core/reclock.h"
#include "kernel/abiput.h"
#include "kernel/fdobjects.h"
#include "kernel/file.h"
#include "kernel/perm.h"
#include "kernel/procfs.h"
#include "kernel/synthfs.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"
#include "kernel/wallclock.h"
#include "kernel/xfsmount.h"

#define AT_SYMLINK_NOFOLLOW 0x100u
#define AT_EACCESS 0x200u
#define AT_NO_AUTOMOUNT 0x800u
#define AT_EMPTY_PATH 0x1000u
#define AT_STATX_SYNC_TYPE 0x6000u

#define MODE_TYPE 0170000u
#define MODE_DIRECTORY 0040000u

struct file_stat {
    uint32_t mode;
    uint32_t nlink;
    uint32_t uid;
    uint32_t gid;
    uint64_t size;
    uint64_t rdev; /* the number of the device the node is, 0 for anything else */
    uint64_t ino; /* the path's identity, the same from stat and fstat: SQLite compares them */
    uint64_t atime; /* seconds */
    uint64_t mtime;
    uint64_t ctime;
    bool has_times;
    bool of_the_disk; /* from this kernel's XFS and nothing mounted over it: an answer that may be kept */
};

/* ── gathering it ───────────────────────────────────────────────────────── */

static bool same(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* A generated file's: its length is found by generating it, because the
 * content is the only thing that knows. A guess would make a reader stop
 * short or wait for bytes that never come. */
static int describe_generated(const char *path, struct file_stat *st) {
    static char sizing[PROCFS_MAX_BYTES];
    uint32_t wrote = 0;
    if (procfs_generate(path, sizing, PROCFS_MAX_BYTES, &wrote) != KERR_OK) {
        return KERR_NOENT;
    }
    st->mode = procfs_is_link(path) ? 0120777u
               : procfs_task(path).part == TASK_COMM ? 0100644u : 0100444u;
    st->size = wrote;
    st->nlink = 1u;
    return KERR_OK;
}

/* A file of the filesystem. **The resolver's file answers even when it is
 * not there**: it opens and reads, but Go's resolver stats it first and, told
 * it does not exist, asked [::1]:53, so no name resolved. */
/* A file on this kernel's XFS, all of it from one look: KERR_NOTSUP when
 * the path is on another filesystem. */
static int describe_native(const char *path, struct file_stat *st) {
    struct xfsmount_attrs a;
    int rc = KCOST(KCOST_STAT_WHOLE, xfsmount_stat_whole(path, &a));
    if (rc != KERR_OK) {
        return rc;
    }
    st->mode = a.mode, st->size = a.size, st->nlink = a.nlink, st->uid = a.uid, st->gid = a.gid;
    st->atime = a.atime_s, st->mtime = a.mtime_s, st->ctime = a.ctime_s;
    st->has_times = a.has_times;
    st->rdev = KCOST(KCOST_STAT_NUMBER, synthfs_number_of(path));
    st->of_the_disk = xfsmount_is_of_the_disk(path);
    return KERR_OK;
}

static int describe_stored(const char *path, struct file_stat *st) {
    int rc = describe_native(path, st);
    if (rc == KERR_OK) {
        return KERR_OK;
    }
    rc = xfsmount_stat_full(path, &st->mode, &st->size, &st->nlink);
    if (rc == KERR_NOENT && same(path, "/etc/resolv.conf")) {
        st->mode = 0100644u;
        st->size = fdobjects_resolv_bytes();
        st->nlink = 1u;
        return KERR_OK;
    }
    if (rc != KERR_OK) {
        return rc;
    }
    if (xfsmount_owner_of(path, &st->uid, &st->gid) != KERR_OK) {
        st->uid = st->gid = 0; /* a filesystem that keeps none: root's, as vfat's */
    }
    st->rdev = synthfs_number_of(path);
    st->has_times = xfsmount_times(path, &st->atime, &st->mtime, &st->ctime) == KERR_OK;
    return KERR_OK;
}

static int describe_path(const char *path, struct file_stat *st) {
    *st = (struct file_stat){.ino = KCOST(KCOST_STAT_IDENTITY, reclock_identity(path))};
    return KCOST(KCOST_STAT_PROCFS, procfs_has(path)) ? describe_generated(path, st) : describe_stored(path, st);
}

/* An object no path names: a pipe, a socket, the console, an epoll. */
static void describe_object(const struct file *f, struct file_stat *st) {
    const char *kind = f->ops->kind != NULL ? f->ops->kind : "";
    st->nlink = 1u;
    st->ino = f->serial;
    if (same(kind, "pipe:")) {
        st->mode = 0010600u;
    } else if (same(kind, "socket:")) {
        st->mode = 0140777u;
    } else if (f->ops->truncate != NULL) {
        st->mode = 0100777u; /* a memfd */
        st->size = f->ops->size((struct file *)f);
    } else {
        st->mode = 0020620u; /* a character device: a stream nobody tries to seek */
    }
}

/* A descriptor's: by the path its object follows (an unlinked file's has
 * moved aside), by the path it was opened at, or by what it is. */
static int describe_fd(int32_t fd, struct file_stat *st) {
    const struct file *f = fd_use(fd);
    const char *path = f != NULL ? fdobjects_file_path(fd) : NULL;
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0, ino = 0;
    bool resolver = false;
    if (f == NULL) {
        return KERR_BADF;
    }
    if (path != NULL) {
        int rc = describe_path(path, st);
        if (fdobjects_stat_of(fd, &mode, &size, &nlink, &ino) == KERR_OK) {
            st->ino = ino; /* fixed at open, as its record locks are */
        }
        return rc;
    }
    *st = (struct file_stat){0};
    if (fdobjects_snapshot_len(fd, &st->size, &resolver)) {
        st->mode = resolver ? 0100644u : 0100444u;
        st->nlink = 1u;
        st->ino = (uint64_t)fd + 1u;
        return KERR_OK;
    }
    if (f->path == NULL || describe_path(f->path, st) != KERR_OK) {
        *st = (struct file_stat){0};
        describe_object(f, st);
    }
    return KERR_OK;
}

/* Whether a *at call names its descriptor itself: an empty path with
 * AT_EMPTY_PATH, or (newer callers) no path at all. */
static bool names_the_descriptor(struct trapframe *tf, uint32_t argno, uint32_t flags) {
    char first = '\0';
    if ((flags & AT_EMPTY_PATH) == 0) {
        return false;
    }
    return sysarg(tf, argno) == 0 ||
           (uspace_copy_in(&first, sysarg(tf, argno), 1) == KERR_OK && first == '\0');
}

/* What a *at call's first two arguments name, its flags considered. */
static int describe_at(struct trapframe *tf, uint32_t flags, struct file_stat *st) {
    char path[SYSCALL_PATH_MAX];
    int rc;
    if (names_the_descriptor(tf, 1, flags)) {
        return describe_fd((int32_t)sysarg(tf, 0), st);
    }
    rc = KCOST(KCOST_STAT_PATH, syscall_path_at(tf, 0, 1, path, (flags & AT_SYMLINK_NOFOLLOW) == 0));
    return rc != KERR_OK ? rc : describe_path(path, st);
}

/* ── struct stat ────────────────────────────────────────────────────────── */

/* `struct stat` as the generic ABI lays it out — which is what riscv64 uses,
 * so these offsets are the ones a Go binary reads.
 *
 * **Written field by field at fixed offsets rather than as a C struct.**
 * This kernel's own `struct` would have to match the ABI's padding exactly,
 * and the one time that was done by declaring a struct — `epoll_event` — it
 * was packed on the assumption that x86-64's layout is everyone's, and a Go
 * runtime dereferenced half a pointer inside `runtime.netpoll`. Offsets in
 * one place, copied out once, cannot drift from a declaration somewhere
 * else. */
#define STAT_BYTES 128u
#define STAT_DEV 0u
#define STAT_INO 8u
#define STAT_MODE 16u
#define STAT_NLINK 20u
#define STAT_UID 24u
#define STAT_GID 28u
#define STAT_RDEV 32u
#define STAT_SIZE 48u
#define STAT_BLKSIZE 56u
#define STAT_BLOCKS 64u
#define STAT_ATIME 72u /* each a seconds then a nanoseconds field, eight bytes apiece */
#define STAT_MTIME 88u
#define STAT_CTIME 104u

/* The block size reported. A program that divides a size by this to size a
 * buffer gets a sensible answer, and `st_blocks` is in 512-byte units
 * whatever it says — a detail that has nothing to do with it and is the
 * usual mistake. */
#define STAT_REPORTED_BLKSIZE 4096u

/* `st` as the ABI's 128 bytes. */
static void stat_bytes(const struct file_stat *st, uint8_t out[STAT_BYTES]) {
    for (uint32_t i = 0; i < STAT_BYTES; i++) {
        out[i] = 0;
    }
    put_stat_u64(out, STAT_DEV, 1u);
    put_stat_u64(out, STAT_INO, st->ino);
    put_stat_u32(out, STAT_MODE, st->mode);
    put_stat_u32(out, STAT_NLINK, st->nlink);
    put_stat_u32(out, STAT_UID, st->uid);
    put_stat_u32(out, STAT_GID, st->gid);
    put_stat_u64(out, STAT_RDEV, st->rdev);
    put_stat_u64(out, STAT_SIZE, st->size);
    put_stat_u32(out, STAT_BLKSIZE, STAT_REPORTED_BLKSIZE);
    /* `st_blocks` is in 512-byte units by definition, regardless of
     * `st_blksize`, rounded up: a file of one byte occupies a block. */
    put_stat_u64(out, STAT_BLOCKS, (st->size + 511u) / 512u);
    put_stat_u64(out, STAT_ATIME, st->atime);
    put_stat_u64(out, STAT_MTIME, st->mtime);
    put_stat_u64(out, STAT_CTIME, st->ctime);
}

static int64_t put_stat(virt_t to, const struct file_stat *st) {
    uint8_t out[STAT_BYTES];
    stat_bytes(st, out);
    return uspace_copy_out(to, out, STAT_BYTES) == KERR_OK ? 0 : KERR_FAULT;
}

/* **An absolute path is read from the program once**, and that one reading is both what is resolved and
 * what the answer is kept under (kernel/statcache.h): read twice, a program could change the path between
 * the two and have one file's answer kept under another's name, for every other program to be given. **And
 * nothing is kept that was reached through /proc or a link of /proc's or of another filesystem**
 * (`syscall_links_of_elsewhere`): `/proc/self/cwd/x` leads each process somewhere else. KERR_AGAIN
 * when the call is not of that kind (a relative path, a descriptor's, another flag): the usual way then. */
static int describe_absolute(struct trapframe *tf, uint32_t flags, struct file_stat *st) {
    char raw[STATCACHE_PATH], path[SYSCALL_PATH_MAX];
    uint8_t out[STAT_BYTES];
    uint64_t as_of = fschange_now(); /* before anything is looked at: a change meanwhile leaves it unkept */
    uint64_t links_before = syscall_links_of_elsewhere();
    const struct uproc *me = uspace_current();
    uint32_t n = 0;
    int rc;
    if (me == NULL || (flags & ~AT_SYMLINK_NOFOLLOW) != 0 ||
        uspace_copy_in_string(raw, sysarg(tf, 1), sizeof raw) != KERR_OK || raw[0] != '/') {
        return KERR_AGAIN;
    }
    do {
        path[n] = raw[n];
    } while (raw[n++] != '\0');
    rc = KCOST(KCOST_STAT_PATH, syscall_resolve(path, (flags & AT_SYMLINK_NOFOLLOW) == 0));
    rc = rc != KERR_OK ? rc : describe_path(path, st);
    if (rc == KERR_OK && st->of_the_disk && xfsmount_is_of_the_disk(raw) && links_before == syscall_links_of_elsewhere()) {
        stat_bytes(st, out);
        statcache_keep(as_of, raw, flags, (struct statcache_asker){me->euid, me->gid}, out);
    }
    return rc;
}

/* `newfstatat(dirfd, path, statbuf, flags)`. */
static int64_t sys_newfstatat(struct trapframe *tf) {
    uint32_t flags = (uint32_t)sysarg(tf, 3);
    struct file_stat st;
    int rc = (flags & ~(AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT | AT_EMPTY_PATH)) != 0 ? KERR_INVAL : describe_absolute(tf, flags, &st);
    if (rc == KERR_AGAIN) {
        rc = describe_at(tf, flags, &st);
    }
    return rc != KERR_OK ? rc : KCOST(KCOST_STAT_PUT, put_stat(sysarg(tf, 2), &st));
}

static int64_t sys_fstat(struct trapframe *tf) {
    struct file_stat st;
    int rc = describe_fd((int32_t)sysarg(tf, 0), &st);
    return rc != KERR_OK ? rc : put_stat(sysarg(tf, 1), &st);
}

/* ── struct statx ───────────────────────────────────────────────────────── */

/* `statx` also says which fields it filled, in `stx_mask`: the times only
 * for a file that has them, so nobody reads a zero as a date. */
#define STATX_BYTES 256u
#define STATX_MASK 0u
#define STATX_BLKSIZE 4u
#define STATX_NLINK 16u
#define STATX_UID 20u
#define STATX_GID 24u
#define STATX_MODE 28u /* 16 bits, with 16 spare after it */
#define STATX_INO 32u
#define STATX_SIZE 40u
#define STATX_BLOCKS 48u
#define STATX_ATIME 64u /* struct statx_timestamp: s64 seconds, u32 nanoseconds, pad */
#define STATX_CTIME 96u
#define STATX_MTIME 112u
#define STATX_RDEV_MAJOR 128u
#define STATX_RDEV_MINOR 132u
#define STATX_DEV_MINOR 140u /* `st_dev` 1 is major 0, minor 1 */
/* The mask's bits, from the ABI: type, mode, nlink, uid, gid, ino, size,
 * blocks; and the three times. */
#define STATX_HAVE (0x001u | 0x002u | 0x004u | 0x008u | 0x010u | 0x100u | 0x200u | 0x400u)
#define STATX_TIMES (0x020u | 0x040u | 0x080u)

static int64_t put_statx(virt_t to, const struct file_stat *st) {
    uint8_t out[STATX_BYTES] = {0};
    put_stat_u32(out, STATX_MASK, STATX_HAVE | (st->has_times ? STATX_TIMES : 0u));
    put_stat_u32(out, STATX_BLKSIZE, STAT_REPORTED_BLKSIZE);
    put_stat_u32(out, STATX_NLINK, st->nlink);
    put_stat_u32(out, STATX_UID, st->uid);
    put_stat_u32(out, STATX_GID, st->gid);
    put_stat_u32(out, STATX_MODE, st->mode & 0xffffu);
    put_stat_u64(out, STATX_INO, st->ino);
    put_stat_u64(out, STATX_SIZE, st->size);
    put_stat_u64(out, STATX_BLOCKS, (st->size + 511u) / 512u);
    put_stat_u64(out, STATX_ATIME, st->atime);
    put_stat_u64(out, STATX_MTIME, st->mtime);
    put_stat_u64(out, STATX_CTIME, st->ctime);
    put_stat_u32(out, STATX_RDEV_MAJOR, (uint32_t)(st->rdev >> 8) & 0xfffu);
    put_stat_u32(out, STATX_RDEV_MINOR, (uint32_t)((st->rdev & 0xffu) | (st->rdev >> 12 & ~0xffull)));
    put_stat_u32(out, STATX_DEV_MINOR, 1u);
    return uspace_copy_out(to, out, STATX_BYTES) == KERR_OK ? 0 : KERR_FAULT;
}

/* `statx(dirfd, path, flags, mask, buf)`. */
static int64_t sys_statx(struct trapframe *tf) {
    uint32_t flags = (uint32_t)sysarg(tf, 2);
    uint32_t known = AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT | AT_EMPTY_PATH | AT_STATX_SYNC_TYPE;
    struct file_stat st;
    int rc = (flags & ~known) != 0 ? KERR_INVAL : describe_at(tf, flags, &st);
    return rc != KERR_OK ? rc : put_statx(sysarg(tf, 4), &st);
}

/* ── access ─────────────────────────────────────────────────────────────── */

/* Whether the caller may use a file in these ways, by its effective identity
 * (what an open will be judged by) or its real one (what `access` asks on
 * behalf of). Running a file needs an execute bit whoever asks. */
static bool may_use(const struct file_stat *st, uint32_t want, bool effective) {
    const struct uproc *me = uspace_current();
    if ((want & ACCESS_EXEC) != 0 && (st->mode & MODE_TYPE) != MODE_DIRECTORY &&
        (st->mode & 0111u) == 0) {
        return false;
    }
    if (effective || (me->uid == me->euid && me->gid == me->egid)) {
        return uspace_may_access(st->uid, st->gid, st->mode, want);
    }
    return access_permitted(me->uid, uspace_group_for(me, me->gid, st->gid), st->uid, st->gid,
                            st->mode, want);
}

static int64_t check_access(struct trapframe *tf, uint32_t flags) {
    uint32_t want = (uint32_t)sysarg(tf, 2);
    struct file_stat st;
    int rc;
    if ((want & ~(ACCESS_READ | ACCESS_WRITE | ACCESS_EXEC)) != 0 ||
        (flags & ~(AT_EACCESS | AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) != 0) {
        return KERR_INVAL;
    }
    rc = describe_at(tf, flags, &st);
    if (rc != KERR_OK || want == 0) {
        return rc;
    }
    return may_use(&st, want, (flags & AT_EACCESS) != 0) ? 0 : KERR_ACCES;
}

/* `faccessat(dirfd, path, mode)`: three arguments, whatever a libc's has. */
static int64_t sys_faccessat(struct trapframe *tf) {
    return check_access(tf, 0);
}

static int64_t sys_faccessat2(struct trapframe *tf) {
    return check_access(tf, (uint32_t)sysarg(tf, 3));
}

/* ── the times ──────────────────────────────────────────────────────────── */

#define UTIME_NOW 0x3fffffffu
#define UTIME_OMIT 0x3ffffffeu

/* One of the two times asked for: now, as it is, or the one given. */
static uint64_t time_asked(const uint64_t pair[2], uint64_t now, uint64_t present) {
    if (pair[1] == UTIME_NOW) {
        return now;
    }
    return pair[1] == UTIME_OMIT ? present : pair[0];
}

/* What `utimensat` acts on: its path, or its descriptor when the path is
 * NULL (which is `futimens`). */
static int times_target(struct trapframe *tf, char *path) {
    const char *of = NULL;
    if (sysarg(tf, 1) != 0) {
        return syscall_path_at(tf, 0, 1, path, (sysarg(tf, 3) & AT_SYMLINK_NOFOLLOW) == 0);
    }
    of = fdobjects_file_path((int32_t)sysarg(tf, 0));
    if (of == NULL) {
        return KERR_BADF;
    }
    for (uint32_t i = 0; i < SYSCALL_PATH_MAX; i++) {
        path[i] = of[i];
        if (of[i] == '\0') {
            return KERR_OK;
        }
    }
    return KERR_NAMETOOLONG;
}

/* `utimensat(dirfd, path, times, flags)`. No times means "both now", which
 * is `touch`. `UTIME_OMIT` keeps what is there, read back first. */
static int64_t sys_utimensat(struct trapframe *tf) {
    char path[SYSCALL_PATH_MAX];
    uint64_t pair[4] = {0, UTIME_NOW, 0, UTIME_NOW}, a = 0, m = 0, c = 0;
    uint64_t now = wallclock_seconds();
    int rc = times_target(tf, path);
    if (rc != KERR_OK) {
        return rc;
    }
    if (sysarg(tf, 2) != 0 && uspace_copy_in(pair, sysarg(tf, 2), sizeof pair) != KERR_OK) {
        return KERR_FAULT;
    }
    if (pair[1] == UTIME_OMIT && pair[3] == UTIME_OMIT) {
        return 0;
    }
    if (pair[1] == UTIME_OMIT || pair[3] == UTIME_OMIT) {
        rc = xfsmount_times(path, &a, &m, &c);
    }
    rc = rc != KERR_OK ? rc : perm_may_set_times(path, pair[1] != UTIME_NOW || pair[3] != UTIME_NOW);
    return rc != KERR_OK ? rc
                         : xfsmount_utimes_path(path, time_asked(pair, now, a),
                                                time_asked(pair + 2, now, m));
}

const struct syscall_entry sys_stat_table[] = {
    {79u, "newfstatat", sys_newfstatat},
    {80u, "fstat", sys_fstat},
    {291u, "statx", sys_statx},
    {48u, "faccessat", sys_faccessat},
    {88u, "utimensat", sys_utimensat},
    {439u, "faccessat2", sys_faccessat2},
    {0, NULL, NULL},
};
