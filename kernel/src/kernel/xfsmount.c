#include "kernel/xfsmount.h"

#include "kernel/wallclock.h"

#include "kernel/fschange.h"
#include "kernel/hwhash.h"
#include "kernel/kcost.h"
#include "lib/sha256.h"

#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "core/xfs/xfs.h"
#include "core/xfs/xfs_internal.h"
#include "arch/riscv/timer.h"
#include "kernel/disk.h"
#include "kernel/klock.h"
#include "kernel/mem.h"
#include "kernel/fatmount.h"
#include "core/vfs.h"
#include "kernel/volumes.h"
#include "kernel/xfsboot.h"

static struct xfs fs;
static struct xfsboot_volume root_own; /* the root's lock and scratch (L1) */

/* The volume lock's entry and exit (below, "the volume lock"), and its modes. */
static struct xfs *enter_root(bool exclusive);
static struct xfs *enter_path(const char *path, const char **within, bool exclusive);
static void leave_volume(struct xfs *vol);
#define XFSMOUNT_JOINED_MAX 1024u /* a directory and a leaf, joined to tell the cache */
#define SHARED false
#define EXCLUSIVE true

static uint64_t now_seconds(void);
static int settle_later(struct xfs *vol);
static uint64_t seen_size(const struct xfs *vol, const struct xfs_inode *ip);
static void tell_the_cache(const char *path, bool removing);
static void tell_the_cache_of_a_read(const char *path);

/* A volume as the layers above name it. */
static uint64_t vol_key(const struct xfs *vol) {
    return (uint64_t)(uintptr_t)vol;
}

/* The wall-clock port, defined below beside the functions it holds. The
 * mount runs above them, and a forward declaration is cheaper than moving a
 * port's definition away from its documentation. */
const struct xfs_clock *xfsmount_clock(void);
static bool mounted;

/* **Policy, which must survive a re-mount; the filesystem's state must
 * not.** `xfsmount_remount` zeroes the whole `struct xfs` so that the
 * filesystem is read as a fresh boot would read it — and that wiped these
 * two along with it, including the one that was supposed to govern the very
 * mount being started. The control that proves the read-only fallback still
 * works was the thing that found it: the knob was set, cleared by the
 * zeroing, and replay ran anyway.
 *
 * They are both test instruments (`-refuse-replay`, `-leave-log-dirty`),
 * which is why they live here rather than being passed to `xfs_mount`: a
 * mount argument for something no real caller sets would be worse. */
static bool policy_no_replay;
static bool policy_skip_unmount;

int xfsmount_attach(void) {
    struct bcache *cache = disk_cache();
    int rc;
    if (cache == NULL) {
        return KERR_NODEV;
    }
    /* Through the boot's repair policy (R6): a root flagged NEEDSREPAIR is
     * repaired before anything uses it. The clock port is installed right
     * after every mount it makes, before anything can charge a quota — a port
     * installed late is a port that was not installed, which this tree has
     * paid for twice. */
    rc = xfsboot_mount(&fs, &root_own, cache, "the root", xfsmount_clock());
    if (rc != KERR_OK) {
        return rc;
    }
    mounted = true;
    /* **Into the table, pointed at rather than mounted again.** This mount
     * is the root filesystem and `volumes_automount` deliberately skips the
     * candidate it came from, so this is what puts it where its label asks
     * — `/` for `ROOT`, `/volumes/<label>` otherwise. Without it the table
     * would describe every filesystem on the machine except the one the
     * machine is running from. */
    volumes_register(&fs, disk_root_volume());
    return KERR_OK;
}

/* The remount itself, with the volume lock held exclusive. */
static int remount_locked(struct bcache *cache) {
    int rc;
    /* **The cache is dropped first.** A re-mount that read the superblock
     * out of the cache would be reading what this kernel last wrote rather
     * than what is on the disk, and the whole point of re-mounting in a
     * test is to see the filesystem as a fresh boot would. */
    rc = mounted ? xfs_flush(&fs) : bcache_flush(cache); /* a checkpoint: the log closes too */
    if (rc != KERR_OK) {
        return rc;
    }
    bcache_invalidate(cache);
    mounted = false;
    /* `xfs_mount` resets the struct itself, keeping exactly the two policy
     * flags set here — so zeroing it a second time from this side would
     * only wipe them again, which is what it used to do. */
    fs.no_replay = policy_no_replay;
    fs.skip_unmount_record = policy_skip_unmount;
    rc = xfs_mount(&fs, cache);
    mounted = rc == KERR_OK;
    return rc;
}

int xfsmount_remount(void) {
    struct bcache *cache = disk_cache();
    int rc;
    /* xfsboot_give_own here too: a self-test may remount with no attach. */
    rc = cache == NULL ? KERR_NODEV : xfsboot_give_own(&fs, &root_own);
    if (rc != KERR_OK) {
        return rc;
    }
    xfs_enter_exclusive(&fs);
    xfsmount_forget_names();
    rc = remount_locked(cache);
    xfs_leave(&fs);
    return rc;
}

void xfsmount_leave_log_dirty(bool on) {
    policy_skip_unmount = on;
    fs.skip_unmount_record = on;
}

bool xfsmount_log_was_dirty(void) {
    return fs.log_was_dirty;
}

bool xfsmount_log_replayed(void) {
    return fs.log_replayed;
}

void xfsmount_refuse_replay(bool on) {
    policy_no_replay = on;
    fs.no_replay = on;
}

/* What a directory walk reports back. The callback form is the filesystem's,
 * so the counting happens here rather than in it. */
struct listing {
    int32_t count;
};

static int show_entry(void *self, const struct xfs_dirent *e) {
    struct listing *l = self;
    l->count++;
    kprintf("xfs:   %.*s%s\n", (int)e->name_len, e->name,
            e->type == XFS_DIR3_FT_DIR ? "/" : "");
    return KERR_OK;
}

int32_t xfsmount_list_root(void) {
    struct xfs_inode root;
    struct listing l = {0};
    struct xfs *vol = enter_root(SHARED);
    int rc = vol == NULL ? KERR_NODEV : xfs_path_lookup(vol, "/", &root);
    rc = rc != KERR_OK ? rc : xfs_dir_list(vol, &root, show_entry, &l);
    leave_volume(vol);
    return rc != KERR_OK ? rc : l.count;
}

/* Reads a file and prints its length and its first line, which is what
 * proves the extent map rather than just the directory. */
/* How much of a file is read at a time. 64 KiB is large enough that the
 * per-read cost disappears and small enough to sit in the heap beside
 * everything else. */
#define HASH_CHUNK 65536u

/* Every byte of `ip` into `state`, HASH_CHUNK at a time through `buf`. */
static int hash_every_chunk(struct xfs *vol, const struct xfs_inode *ip, uint8_t *buf,
                            struct hwhash *state) {
    uint64_t at = 0;
    while (at < ip->size) {
        uint64_t left = ip->size - at;
        uint32_t want = left < HASH_CHUNK ? (uint32_t)left : HASH_CHUNK;
        uint32_t got = 0;
        int rc = xfs_file_read(vol, ip, at, buf, want, &got);
        if (rc != KERR_OK || got == 0) {
            return rc != KERR_OK ? rc : KERR_IO;
        }
        hwhash_update(state, buf, got);
        at += got;
        klock_let_others_in(); /* a 10 MB program is 160 chunks: not one hold (K4) */
    }
    return KERR_OK;
}

/* One pass over the file: by the chip's engine when `engine` and it is to be had (kernel/hwhash.h). */
static int hash_once(struct xfs *vol, const struct xfs_inode *ip, uint8_t *buf, bool engine, uint8_t digest[32]) {
    struct hwhash state;
    int rc, ended;
    hwhash_begin(&state, engine);
    rc = hash_every_chunk(vol, ip, buf, &state);
    ended = hwhash_final(&state, digest); /* always: it gives the engine back */
    return rc != KERR_OK ? rc : ended;
}

/* The hash of a file on `vol`, entered. An engine that failed on the way costs a second pass by the processor. */
static int hash_in(struct xfs *vol, const char *path, uint8_t digest[32], uint64_t *size) {
    struct xfs_inode ip;
    uint8_t *buf;
    int rc = xfs_path_lookup(vol, path, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    buf = kzalloc(HASH_CHUNK);
    if (buf == NULL) {
        return KERR_NOMEM;
    }
    rc = hash_once(vol, &ip, buf, true, digest);
    if (rc == KERR_IO) {
        rc = hash_once(vol, &ip, buf, false, digest);
    }
    if (rc == KERR_OK) {
        *size = ip.size;
    }
    kfree(buf);
    return rc;
}

static int xfsmount_hash_file_past_the_cache(const char *path, uint8_t digest[32], uint64_t *size) {
    struct xfs *vol = enter_root(SHARED);
    int rc = vol == NULL ? KERR_NODEV : hash_in(vol, path, digest, size);
    leave_volume(vol);
    return rc;
}

int xfsmount_hash_file(const char *path, uint8_t digest[32], uint64_t *size) {
    tell_the_cache_of_a_read(path); /* what programs wrote and the filesystem lacks, first */
    return xfsmount_hash_file_past_the_cache(path, digest, size);
}

/* Which filesystem answers for a path, and the path within it.
 *
 * **The mount table first, and this single mount only as a fallback.** The
 * table is what makes a path mean something — `/volumes/DATA/x` has to
 * reach the DATA volume — and the fallback is what keeps every caller
 * written before the table existed working: a kernel that mounted one
 * filesystem by hand (`minikern.disk=`, the self-tests) still resolves
 * through it. Dropping the fallback would be tidier and would break the
 * board tests, which mount a RAM disk directly. */
/* The permission bits a new file gets, with the caller's umask applied.
 *
 * **This exists so that `umask` is a setting rather than a stored number.**
 * A per-process field nothing consults is the failure this tree has recorded
 * seven times — a mechanism complete, commented and never read — so the
 * syscall and the create path went in together rather than the syscall
 * first.
 *
 * `0666` is the base for a file, which is what every Unix grants before the
 * mask: the execute bit is never given by a create, because a program that
 * wants one says so. A process with no `umask` set has zero, which grants
 * all six bits and is what this kernel did before the field existed — so
 * nothing changes for a caller that never asks.
 */
/* **Installed, not called.** This file must not learn what a process is:
 * `uspace` depends on it for `execve`, so an include the other way would
 * invert the layering — which is why the wall clock arrived here the same
 * way. The composition root installs a reader; until it does, the mask is
 * zero and a create grants what it always did. */
static uint32_t (*umask_source)(void);

void xfsmount_set_umask_source(uint32_t (*source)(void)) {
    umask_source = source;
}

static uint32_t create_permissions(uint32_t base) {
    uint32_t mask = umask_source == NULL ? 0u : umask_source();
    return base & ~mask & 07777u;
}

uint32_t xfsmount_create_permissions(uint32_t base) {
    return create_permissions(base);
}

/* The XFS volume a path is on, and the path inside it.
 *
 * NULL for a path on a FAT volume, which `volumes_resolve` marks by leaving
 * `within` NULL: falling back to the root there would answer for `/boot`
 * out of the root filesystem. Every call asks the mount table
 * (`vfs_resolve`) first; one a mounted filesystem cannot serve says so. */
static struct xfs *owner_of(const char *path, const char **within) {
    struct xfs *v = volumes_resolve(path, within);
    if (v != NULL || *within == NULL) {
        return v;
    }
    *within = path;
    return mounted ? &fs : NULL;
}

/* ── the volume lock (ROADMAP §3 L1; core/xfs/xfs.h "the volume lock") ──────
 *
 * **Every public function here that reaches an XFS volume enters it through
 * `enter_volume` and leaves through `leave_volume`, around everything it does
 * there, and calls no other public function in between** — the lock is not
 * re-entrant. Shared for an operation that only reads, exclusive for one that
 * writes or flushes; attribute reads are exclusive (static scratch). Taken
 * only on the XFS branch, after `vfs_resolve` has said the path is not on a
 * mounted filesystem (an overlay's layers come back through these functions).
 * A callback handed in (`xfsmount_list`, `xfsmount_attr_list`) runs with the
 * lock held and must not enter a filesystem.
 */

/* `vol`, entered — or NULL when there is none, or when it was unmounted
 * while this waited for the lock (`volumes_umount` marks it so, exclusive). */
/* ── names kept in memory ──────────────────────────────────────────────
 *
 * **What a path's prefix names, remembered** (2026-12-24). A `stat` walked its
 * path from the root once for every prefix (is it a link?) and three times
 * more whole (the mode, the owner, the times), every component a directory
 * search and an inode read: 0.4 ms for `/bin/sh`, 1.1 ms for a path of five
 * components, and over half of the kernel lock's time while Firefox started.
 *
 * An entry is a volume and a path inside it, and what the directory search
 * said: an inode number, or that there is no such name. **Entries are made
 * and used only under a shared hold of the volume, and every exclusive hold
 * forgets them all** (`names_changed`, in `enter_volume`): nothing can change
 * a name without one, so an entry is never older than the last change. What
 * an inode holds (its mode, size, times) is not kept here: it is read each
 * time. `minikern.nonames` is the control. */
#define NAMES 4096u
#define NAME_TEXT 110u
#define NAME_UNKNOWN 0u
#define NAME_DIR 1u
#define NAME_LINK 2u
#define NAME_OTHER 3u

struct name_entry {
    uint64_t as_of; /* `names_as_of` when it was made; any other value: forgotten */
    const struct xfs *vol;
    uint64_t ino;
    int32_t rc; /* KERR_OK, or what the search answered (KERR_NOENT) */
    uint16_t len;
    uint8_t kind; /* NAME_UNKNOWN until its inode was read once: then a directory, a link or neither */
    char text[NAME_TEXT];
};

static struct name_entry names[NAMES];
static uint64_t names_as_of = 1;
static bool names_off;
static uint32_t names_paused; /* a live repair is changing names under a shared hold */
static uint64_t names_found, names_searched;

void xfsmount_txn_counts(uint64_t *outside, uint64_t *in_parts) {
    *outside = 0;
    *in_parts = 0;
    if (mounted) {
        xfs_txn_counts(&fs, outside, in_parts);
    }
}

void xfsmount_keep_names(bool on) {
    names_off = !on;
}

void xfsmount_forget_names(void) {
    names_as_of++;
}

bool xfsmount_is_of_the_disk(const char *path) {
    const char *in = NULL;
    return path != NULL && path[0] == '/' && vfs_resolve(path, &in) == NULL;
}

void xfsmount_log_chunks(uint64_t *logged, uint64_t *spared) {
    *logged = *spared = 0;
    if (mounted) {
        xfs_txn_chunks(&fs, logged, spared);
    }
}

static int enter_and_look_up(const char *path, bool exclusive, struct xfs **vol, struct xfs_inode *ip);

/* What the filesystem's smallest steps cost on the root volume, in cycles each, for `/proc/primcost`: a block
 * of the cache taken and let go, one inode read, a group's inode header fetched, a path looked up. */
void xfsmount_primcosts(uint64_t out[4]) {
    struct xfs_inode ip;
    struct bbuf *b = NULL;
    uint8_t *agi = NULL;
    uint64_t t[5];
    out[0] = out[1] = out[2] = out[3] = 0;
    if (!mounted) {
        return;
    }
    __asm__ volatile("rdcycle %0" : "=r"(t[0]));
    for (uint32_t i = 0; i < 2000u; i++) {
        if (bcache_get(fs.cache, 64u + i % 4u, &b) == KERR_OK) {
            bcache_put(fs.cache, b);
        }
    }
    __asm__ volatile("rdcycle %0" : "=r"(t[1]));
    for (uint32_t i = 0; i < 2000u; i++) {
        (void)xfs_inode_read(&fs, fs.rootino, &ip);
    }
    __asm__ volatile("rdcycle %0" : "=r"(t[2]));
    for (uint32_t i = 0; i < 2000u; i++) {
        if (xfs_agi_get(&fs, 0, &b, &agi) == KERR_OK) {
            bcache_put(fs.cache, b);
        }
    }
    __asm__ volatile("rdcycle %0" : "=r"(t[3]));
    for (uint32_t i = 0; i < 2000u; i++) {
        struct xfs *vol = NULL;
        if (enter_and_look_up("/etc/hostname", SHARED, &vol, &ip) == KERR_OK) {
            leave_volume(vol);
        }
    }
    __asm__ volatile("rdcycle %0" : "=r"(t[4]));
    for (uint32_t i = 0; i < 4u; i++) {
        out[i] = (t[i + 1u] - t[i]) / 2000u;
    }
}

uint64_t xfsmount_operations_waited(void) {
    return mounted ? xfs_txn_waited(&fs) : 0u;
}

void xfsmount_name_counts(uint64_t *found, uint64_t *searched) {
    *found = names_found;
    *searched = names_searched;
}

/* The entry a prefix of `len` bytes of `path` would be in. */
static struct name_entry *name_slot(const struct xfs *vol, const char *path, uint32_t len) {
    uint64_t h = 0xcbf29ce484222325ull ^ (uint64_t)(uintptr_t)vol;
    for (uint32_t i = 0; i < len; i++) {
        h = (h ^ (uint8_t)path[i]) * 0x100000001b3ull;
    }
    return &names[(h ^ (h >> 29)) % NAMES];
}

static bool name_is(const struct name_entry *e, const struct xfs *vol, const char *path, uint32_t len) {
    if (e->as_of != names_as_of || e->vol != vol || e->len != len) {
        return false;
    }
    for (uint32_t i = 0; i < len; i++) {
        if (e->text[i] != path[i]) {
            return false;
        }
    }
    return true;
}

static uint8_t kind_of_inode(const struct xfs_inode *ip) {
    return xfs_is_dir(ip) ? NAME_DIR : (xfs_is_link(ip) ? NAME_LINK : NAME_OTHER);
}

/* A walk of a path, a component at a time. `out` holds inode `ino` only when
 * `loaded`: **an inode is read when something needs more than its number and
 * kind**, which for a path whose prefixes are all remembered is once, at the
 * end. Reading one at every step was 72 inode reads for a `stat` of five
 * components, 8 us each. */
struct name_walk {
    struct xfs *vol;
    struct xfs_inode *out;
    uint64_t ino;
    uint8_t kind;
    bool loaded;
};

static int walk_load(struct name_walk *w) {
    int rc = w->loaded ? KERR_OK : xfs_inode_read(w->vol, w->ino, w->out);
    if (rc == KERR_OK) {
        w->loaded = true;
        w->kind = kind_of_inode(w->out);
    }
    return rc;
}

/* Remembers what a search of the walk's directory answered for the first
 * `len` bytes of `path`. `as_of` is from before the search: a change made
 * while it slept leaves the entry already forgotten. */
static void keep_name(const struct name_walk *w, const char *path, uint32_t len, int rc, uint64_t ino,
                      uint64_t as_of) {
    struct name_entry *e = name_slot(w->vol, path, len);
    if (names_off || names_paused != 0 || len > NAME_TEXT || (rc != KERR_OK && rc != KERR_NOENT)) {
        return;
    }
    *e = (struct name_entry){.as_of = as_of, .vol = w->vol, .ino = rc == KERR_OK ? ino : 0u, .rc = rc,
                             .len = (uint16_t)len, .kind = NAME_UNKNOWN};
    for (uint32_t i = 0; i < len; i++) {
        e->text[i] = path[i];
    }
}

/* One step: the component `name` of the directory the walk stands in,
 * `path[0..len)` being the whole prefix it ends. From memory, or by reading
 * the directory's inode and searching it. */
static int walk_step(struct name_walk *w, const char *path, uint32_t len, const char *name, uint32_t namelen) {
    struct name_entry *e = name_slot(w->vol, path, len);
    uint64_t as_of = names_as_of, ino = 0;
    int rc;
    if (!names_off && names_paused == 0 && name_is(e, w->vol, path, len)) {
        names_found++;
        w->ino = e->ino;
        w->kind = e->kind;
        w->loaded = false;
        return e->rc;
    }
    names_searched++;
    rc = walk_load(w);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(w->vol, w->out, name, namelen, &ino);
    keep_name(w, path, len, rc, ino, as_of);
    w->ino = ino;
    w->kind = NAME_UNKNOWN;
    w->loaded = false;
    return rc;
}

/* The kind of what the walk stands on, its inode read if nobody noted the
 * kind yet, and noted in the entry for `path[0..len)` for the next walk. */
static int walk_kind(struct name_walk *w, const char *path, uint32_t len) {
    struct name_entry *e = name_slot(w->vol, path, len);
    int rc = w->kind != NAME_UNKNOWN ? KERR_OK : walk_load(w);
    if (rc == KERR_OK && !names_off && names_paused == 0 && name_is(e, w->vol, path, len) &&
        e->ino == w->ino) {
        e->kind = w->kind;
    }
    return rc;
}

/* The next component of `path` from `*at`: where it starts and its length
 * (0 at the path's end); `*at` moved past it. */
static uint32_t next_name(const char *path, uint32_t *at, uint32_t *start) {
    uint32_t len = 0;
    while (path[*at] == '/') {
        (*at)++;
    }
    *start = *at;
    while (path[*start + len] != '\0' && path[*start + len] != '/') {
        len++;
    }
    *at = *start + len;
    return len;
}

/* `xfs_path_lookup` through the names kept: the same answers, a directory
 * searched only for a prefix nobody asked about since the last change, and
 * one inode read at the end. For a caller that holds the volume shared. */
static int look_up_kept(struct xfs *vol, const char *path, struct xfs_inode *out) {
    struct name_walk w = {.vol = vol, .out = out, .ino = vol->rootino, .kind = NAME_DIR};
    uint32_t at = 0, start = 0, stands_at = 0, len;
    int rc = path == NULL || path[0] != '/' ? KERR_INVAL : KERR_OK;
    for (uint32_t depth = 0; rc == KERR_OK && (len = next_name(path, &at, &start)) != 0; depth++) {
        if (depth == XFS_PATH_DEPTH) {
            return KERR_NAMETOOLONG;
        }
        rc = walk_kind(&w, path, stands_at); /* what it stands on must be a directory */
        if (rc == KERR_OK && w.kind != NAME_DIR) {
            return KERR_NOTDIR;
        }
        rc = rc != KERR_OK ? rc : walk_step(&w, path, at, path + start, len);
        stands_at = at;
    }
    rc = rc != KERR_OK ? rc : walk_load(&w);
    return rc != KERR_OK ? rc : walk_kind(&w, path, stands_at); /* its kind noted for whoever asks next */
}

/* What kind of thing `path` names on `vol`, **from the names kept alone**:
 * no lock, no inode read. KERR_OK with the kind, the remembered error
 * (KERR_NOENT, KERR_NOTDIR), or KERR_AGAIN when memory does not say: then
 * the caller enters the volume and looks. Safe without the volume's lock:
 * an entry stands only while nobody has held the volume exclusive since it
 * was made, and whoever does forgets them all before it changes anything. */
static int kept_kind(const struct xfs *vol, const char *path, uint8_t *kind) {
    uint32_t at = 0, start = 0, len;
    *kind = NAME_DIR;
    if (names_off || names_paused != 0 || vol == NULL || !vol->mounted || path[0] != '/') {
        return KERR_AGAIN;
    }
    while ((len = next_name(path, &at, &start)) != 0) {
        const struct name_entry *e = name_slot(vol, path, at);
        if (*kind != NAME_DIR) {
            return KERR_NOTDIR;
        }
        if (at > NAME_TEXT || !name_is(e, vol, path, at) || (e->rc == KERR_OK && e->kind == NAME_UNKNOWN)) {
            return KERR_AGAIN;
        }
        if (e->rc != KERR_OK) {
            return e->rc;
        }
        *kind = e->kind;
    }
    return KERR_OK;
}

/* Enters a volume; `names` says an exclusive holder may change names (all
 * but the page cache's writes of a file's contents and length). */
static struct xfs *enter_volume_for(struct xfs *vol, bool exclusive, bool names);

static struct xfs *enter_volume(struct xfs *vol, bool exclusive) {
    return enter_volume_for(vol, exclusive, true);
}

static struct xfs *enter_volume_for(struct xfs *vol, bool exclusive, bool names) {
    if (vol == NULL) {
        return NULL;
    }
    if (exclusive) {
        fschange_note(); /* whatever is changed under this hold, no answer kept from before it stands */
        xfs_enter_exclusive(vol);
        if (names) {
            xfsmount_forget_names(); /* with the lock held: nobody looks a name up until it is let go */
        }
    } else {
        xfs_enter_shared(vol);
    }
    if (!vol->mounted) {
        xfs_leave(vol);
        return NULL;
    }
    return vol;
}

static void leave_volume(struct xfs *vol) {
    if (vol != NULL) {
        if (vol->lock_exclusive_here) {
            fschange_note(); /* and after the change: an answer looked up while this hold was waited for is void too */
        }
        xfs_leave(vol);
    }
}

/* The volume `path` is on, entered; `*within` the path inside it. */
static struct xfs *enter_path(const char *path, const char **within, bool exclusive) {
    *within = path;
    return enter_volume(owner_of(path, within), exclusive);
}

static uint32_t name_length(const char *name); /* below */

/* **Entered to change something that is no name** (a file's contents, length, mode, owner, times), or one
 * name that the caller then forgets by itself (`forget_the_name`): the names kept stay (the
 * file-operations investigation, 2027-01-01: every exclusive hold forgot them all, so the `open` after any
 * write walked its path through the directories' blocks again, half a millisecond of it). What a name is kept
 * as is an inode's number and whether it is a directory, a link or neither, and none of these changes that. */
static struct xfs *enter_path_keeping_names(const char *path, const char **within) {
    *within = path;
    return enter_volume_for(owner_of(path, within), EXCLUSIVE, false);
}

/* The kept name of `leaf` in the directory `within` of `vol`, forgotten: for the making or the removing of
 * one name, under the exclusive hold. Its slot is found as a lookup finds it, by the path's text; the
 * directory's path is taken with and without a `/` at its end, and a path too long to be kept has no entry.
 * (The first version looked through all 4,096 entries for the last component: 600 KiB read for one name.) */
/* `within` and `leaf` spelt as one path, as a lookup spells it: its length, or 0 when it is too long to
 * be kept (`*too_long`: even the directory does not fit, and nothing can be said of its names). */
static uint32_t spell_the_name(const char *within, const char *leaf, char *path, bool *too_long) {
    uint32_t n = 0, leaflen = name_length(leaf);
    *too_long = false;
    while (within[n] != '\0' && n < NAME_TEXT) {
        path[n] = within[n];
        n++;
    }
    while (n > 0 && path[n - 1u] == '/') {
        n--; /* the root, or a directory spelt with its slash */
    }
    if (within[n] != '\0' && within[n] != '/') {
        *too_long = true;
        return 0;
    }
    if (n + 1u + leaflen > NAME_TEXT) {
        return 0; /* no entry is that long */
    }
    path[n++] = '/';
    for (uint32_t i = 0; i < leaflen; i++) {
        path[n++] = leaf[i];
    }
    return n;
}

static void forget_the_name(const struct xfs *vol, const char *within, const char *leaf) {
    char path[NAME_TEXT + 2u];
    bool too_long = false;
    uint32_t n = spell_the_name(within, leaf, path, &too_long);
    if (too_long) {
        xfsmount_forget_names(); /* too long to spell here: everything, rather than a name left standing */
    } else if (n != 0) {
        struct name_entry *e = name_slot(vol, path, n);
        if (name_is(e, vol, path, n)) {
            e->as_of = 0;
        }
    }
}

/* **What the holder has just made of a name, kept** (2027-01-02): `ino` for a name it made, 0 for one it
 * removed. Forgetting the name instead sent the next question about it (is it a link, may it be written,
 * which pages are its) to the directory on the disk: 6 to 8 us after every file made and every file
 * removed. Under the exclusive hold that made the change, so nobody has looked meanwhile. */
static void keep_the_name_now(struct xfs *vol, const char *within, const char *leaf, uint64_t ino) {
    char path[NAME_TEXT + 2u];
    bool too_long = false;
    uint32_t n = spell_the_name(within, leaf, path, &too_long);
    struct name_entry *e;
    if (too_long) {
        xfsmount_forget_names();
        return;
    }
    if (n == 0 || names_off || names_paused != 0) {
        return;
    }
    e = name_slot(vol, path, n);
    *e = (struct name_entry){.as_of = names_as_of, .vol = vol, .ino = ino, .rc = ino != 0 ? KERR_OK : KERR_NOENT,
                             .len = (uint16_t)n, .kind = NAME_UNKNOWN};
    for (uint32_t i = 0; i < n; i++) {
        e->text[i] = path[i];
    }
}

/* The root filesystem, entered — what the root-relative calls act on. */
static struct xfs *enter_root(bool exclusive) {
    return enter_volume(mounted ? &fs : NULL, exclusive);
}

/* The volume `path` is on, entered, and the path's inode in `*ip`. On
 * KERR_OK the caller leaves `*vol`; on anything else it has been left (and
 * `*vol` is NULL). `noinline`: `ip` is the caller's, and an inode inlined
 * beside another on one frame crosses the kernel's 1 KiB limit. */
/* **The last few paths looked up, with their inodes** (the file-operations goal, 2027-01-01). One `open`
 * with O_CREAT and the `unlink` after it asked twenty-three times what a path is (is it a link, may it be
 * written, what kind, whose, which pages are its), each a walk and an inode read, and between two changes
 * the answer is the same. Kept by the path's text under a shared hold; an entry stands while nothing has
 * changed on any filesystem since it was made (`fschange_now`: every exclusive hold counts when it is asked
 * for and again when it is let go). "No such name" is kept like any answer. */
#define LOOKED_UP 8u
#define LOOKED_UP_PATH 96u

static struct looked_up {
    uint64_t as_of;
    const struct xfs *vol;
    uint32_t len;
    int rc;
    char path[LOOKED_UP_PATH];
    struct xfs_inode ip;
} looked_up[LOOKED_UP];
static uint32_t looked_up_next;
static uint64_t lookups_from_memory, lookups_walked;

void xfsmount_lately_counts(uint64_t *from_memory, uint64_t *walked) {
    *from_memory = lookups_from_memory, *walked = lookups_walked;
}

static uint32_t text_length(const char *path, uint32_t most) {
    uint32_t n = 0;
    while (n < most && path[n] != '\0') {
        n++;
    }
    return n;
}

/* `look_up_kept` through the paths looked up lately. For a caller that holds `vol` shared. */
static int look_up_lately(struct xfs *vol, const char *within, struct xfs_inode *ip) {
    uint32_t len = text_length(within, LOOKED_UP_PATH);
    uint64_t now = fschange_now();
    struct looked_up *e;
    for (uint32_t i = 0; len < LOOKED_UP_PATH && i < LOOKED_UP; i++) {
        e = &looked_up[i];
        if (e->as_of == now && e->vol == vol && e->len == len && __builtin_memcmp(e->path, within, len) == 0) {
            *ip = e->ip;
            lookups_from_memory++;
            return e->rc;
        }
    }
    lookups_walked++;
    e = &looked_up[looked_up_next++ % LOOKED_UP];
    e->as_of = 0; /* not an answer while it is being made: the walk may wait for the disk */
    e->rc = look_up_kept(vol, within, ip);
    if (len < LOOKED_UP_PATH && (e->rc == KERR_OK || e->rc == KERR_NOENT) && now == fschange_now()) {
        e->vol = vol, e->len = len, e->ip = *ip;
        __builtin_memcpy(e->path, within, len);
        e->as_of = now;
    }
    return e->rc;
}

/* A path looked up **under an exclusive hold**, through the names kept (2027-01-01). Such a hold walked
 * every directory of the path on the disk (`xfs_path_lookup`), a block-format directory entry by entry:
 * 630 entries looked at for each file made and removed in a directory under /root. The names kept are
 * right here too: nobody else changes one meanwhile, and whoever holds the volume to change a name forgets
 * that name before it lets go (`forget_the_name`, or all of them). Not through `look_up_lately`: the holder
 * is about to change what it looks up. */
static int look_up_held(struct xfs *vol, const char *within, struct xfs_inode *ip) {
    return look_up_kept(vol, within, ip);
}

static __attribute__((noinline)) int enter_and_look_up(const char *path, bool exclusive,
                                                        struct xfs **vol, struct xfs_inode *ip) {
    const char *within = NULL;
    int rc;
    *vol = exclusive ? enter_path_keeping_names(path, &within) : enter_path(path, &within, exclusive);
    within = within[0] == '\0' ? "/" : within;
    rc = *vol == NULL ? KERR_NODEV
                      : (exclusive ? look_up_held(*vol, within, ip) : look_up_lately(*vol, within, ip));
    if (rc != KERR_OK) {
        leave_volume(*vol);
        *vol = NULL;
    }
    return rc;
}


/* A mounted filesystem's answer to stat's owner question: its own, or
 * root's when it keeps no owners. */
static int other_stat(const struct vfs_mount *mount, const char *in, uint32_t *uid,
                      uint32_t *gid, uint32_t *mode) {
    const struct vfs_ops *ops = mount->ops; /* copied: an umount may move the slot while this sleeps */
    void *self = mount->self;
    uint64_t size = 0;
    uint32_t nlink = 0, got_mode = 0, u = 0, g = 0;
    int rc = ops->stat_full(self, in, &got_mode, &size, &nlink);
    rc = rc != KERR_OK ? rc : ops->owner(self, in, &u, &g);
    if (rc == KERR_OK && uid != NULL) {
        *uid = u;
    }
    if (rc == KERR_OK && gid != NULL) {
        *gid = g;
    }
    if (rc == KERR_OK && mode != NULL) {
        *mode = got_mode;
    }
    return rc;
}

/* `xfsmount_show_file` on `vol`, entered. */
static int show_file_in(struct xfs *vol, const char *path, const char *within) {
    struct xfs_inode ip;
    char *buf;
    uint32_t got = 0;
    int rc = xfs_path_lookup(vol, within, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    buf = kzalloc(512u);
    if (buf == NULL) {
        return KERR_NOMEM;
    }
    rc = xfs_file_read(vol, &ip, 0, buf, 511u, &got);
    if (rc == KERR_OK) {
        /* One line of it: a file's first bytes prove the data path, and the
         * whole file would prove the same thing less legibly. */
        for (uint32_t i = 0; i < got; i++) {
            buf[i] = buf[i] == '\n' ? '\0' : buf[i];
        }
        kprintf("xfs: %s is %llu bytes, begins \"%s\"\n", path, (unsigned long long)ip.size, buf);
    }
    kfree(buf);
    return rc;
}

int xfsmount_show_file(const char *path) {
    const char *within = NULL;
    struct xfs *vol = enter_path(path, &within, SHARED);
    int rc = vol == NULL ? KERR_NODEV : show_file_in(vol, path, within);
    leave_volume(vol);
    return rc;
}

int xfsmount_identity(const char *path, uint64_t *ino, uint64_t *size, uint32_t *uid, uint32_t *mode) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    if (vfs_resolve(path, &in) != NULL) {
        return KERR_NOTSUP;
    }
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc == KERR_OK) {
        *ino = ip.ino, *size = seen_size(vol, &ip), *uid = ip.uid, *mode = ip.mode;
        leave_volume(vol);
    }
    return rc;
}

/* Who is told that the file at a path is about to be truncated, removed or
 * replaced, while the path still names it: the filesystem's cache, which
 * lives above this layer. */
static void (*change_hook)(const char *path);

void xfsmount_set_change_hook(void (*hook)(const char *path)) {
    change_hook = hook;
}

static void about_to_change(const char *path) {
    if (change_hook != NULL) {
        change_hook(path);
    }
}

int xfsmount_file_key(const char *path, uint64_t *volume, uint64_t *ino, uint64_t *size) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    if (vfs_resolve(path, &in) != NULL) {
        return KERR_NOTSUP;
    }
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc == KERR_OK) {
        *volume = vol_key(vol), *ino = ip.ino, *size = seen_size(vol, &ip);
        leave_volume(vol);
    }
    return rc;
}

int xfsmount_stat_whole(const char *path, struct xfsmount_attrs *a) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    if (vfs_resolve(path, &in) != NULL) {
        return KERR_NOTSUP;
    }
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    *a = (struct xfsmount_attrs){.mode = ip.mode, .nlink = ip.nlink, .uid = ip.uid, .gid = ip.gid,
                                 .size = seen_size(vol, &ip)};
    a->has_times = xfs_times(vol, &ip, &a->atime_s, &a->mtime_s, &a->ctime_s) == KERR_OK;
    leave_volume(vol);
    return KERR_OK;
}

int xfsmount_stat_full(const char *path, uint32_t *mode, uint64_t *size, uint32_t *nlink) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->stat_full(m->self, in, mode, size, nlink);
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc == KERR_OK) {
        *mode = ip.mode;
        *size = seen_size(vol, &ip);
        *nlink = ip.nlink;
        leave_volume(vol);
    }
    return rc;
}

int xfsmount_list(const char *path, xfs_dirent_fn fn, void *self) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->list(m->self, in, fn, self);
    }
    struct xfs *vol = NULL;
    struct xfs_inode dir;
    int rc = enter_and_look_up(path, SHARED, &vol, &dir);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_is_dir(&dir) ? xfs_dir_list(vol, &dir, fn, self) : KERR_NOTDIR;
    leave_volume(vol);
    return rc;
}


/* Who owns a path and what its mode is.
 *
 * Reported rather than enforced **here**, deliberately. This layer is the
 * filesystem's and knows nothing about processes; the permission rule needs
 * to know who is asking, which is the process layer's business. Putting the
 * check in this function would have the hexagon reaching outward — and the
 * dependency would be circular besides.
 *
 * So: ownership is parsed (it was not, until there was something to check
 * it against) and handed up, `core/access.c` holds the rule, and the check
 * belongs at whatever opens a file on behalf of a process. There is no such
 * caller yet — regular-file `openat` is §3 of the roadmap — which is stated
 * rather than papered over with a check that only ever sees root. */
int xfsmount_stat(const char *path, uint32_t *uid, uint32_t *gid, uint32_t *mode) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return other_stat(m, in, uid, gid, mode);
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    /* **The volume the path is on**, not the root filesystem: a file on
     * a second XFS volume (`/volumes/DATA/x`) was looked for on the root,
     * so it could be listed but not opened for reading. */
    int rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    leave_volume(vol);
    if (uid != NULL) {
        *uid = ip.uid;
    }
    if (gid != NULL) {
        *gid = ip.gid;
    }
    if (mode != NULL) {
        *mode = ip.mode;
    }
    return KERR_OK;
}

/* Where a file's pages actually live on the device.
 *
 * **What makes a swap *file* possible without a filesystem that can write.**
 * A swapfile is only ever overwritten in place: its blocks are allocated
 * once, by whoever created it, and swapping changes no metadata — no size,
 * no extent map, no allocation. So the kernel resolves the file's blocks
 * once, here, and then reads and writes them as blocks. That is how Linux
 * does it too, and it is why this works on a filesystem this kernel mounts
 * read-only.
 *
 * Every page must be backed by a **written** extent. A hole or an unwritten
 * extent reads as zeroes and has nowhere to put a page, so a sparse file is
 * refused rather than half used — which is also what `swapon` does on
 * Linux, and for the same reason.
 *
 * Reports byte offsets into the device, because that is what the block
 * cache takes. */
static int map_in(struct xfs *vol, const char *path, uint64_t *offsets, uint32_t max,
                  uint32_t *pages) {
    struct xfs_inode ip;
    uint32_t want;
    int rc = xfs_path_lookup(vol, path, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    if (ip.size < XFSMOUNT_PAGE_BYTES) {
        return KERR_INVAL; /* nothing to swap into */
    }
    want = (uint32_t)(ip.size / XFSMOUNT_PAGE_BYTES);
    *pages = want < max ? want : max;
    for (uint32_t i = 0; i < *pages; i++) {
        struct xfs_extent e;
        uint64_t fileblock = (uint64_t)i * XFSMOUNT_PAGE_BYTES / vol->blocksize;
        rc = xfs_bmap(vol, &ip, fileblock, &e);
        if (rc != KERR_OK) {
            return rc == KERR_NOENT ? KERR_INVAL : rc; /* a hole: not usable */
        }
        if (e.unwritten) {
            return KERR_INVAL; /* allocated but never written: the same */
        }
        offsets[i] = (uint64_t)xfs_fsb_to_block(vol, e.startblock + (fileblock - e.startoff)) *
                     vol->blocksize;
    }
    return KERR_OK;
}

static int xfsmount_map_file_past_the_cache(const char *path, uint64_t *offsets, uint32_t max, uint32_t *pages) {
    struct xfs *vol = enter_root(SHARED);
    int rc = vol == NULL ? KERR_NODEV : map_in(vol, path, offsets, max, pages);
    leave_volume(vol);
    return rc;
}

int xfsmount_map_file(const char *path, uint64_t *offsets, uint32_t max, uint32_t *pages) {
    tell_the_cache_of_a_read(path); /* what programs wrote and the filesystem lacks, first */
    return xfsmount_map_file_past_the_cache(path, offsets, max, pages);
}

/* The whole of the file `ip` on `vol`, entered, into a new allocation. */
/* A whole file is read this much at a time: the filesystem read one of 22 MB
 * in a call, and copying out what each device read brought held the kernel
 * lock 5 ms at a time (plan K4). */
#define WHOLE_READ_PIECE (256u * 1024u)

/* The file's bytes into `buf`, all `ip->size` of them, in whatever pieces
 * the filesystem gives: a read may stop at an extent boundary, and a loop
 * that assumes one call is enough works until the first file that is not
 * contiguous. Between pieces the lock goes to whoever waits: the buffer is
 * this call's, and the volume's own lock keeps the file as it is. */
static int read_all_of(struct xfs *vol, const struct xfs_inode *ip, uint8_t *buf) {
    uint32_t got = 0, at = 0;
    while (at < ip->size) {
        uint32_t left = (uint32_t)ip->size - at;
        int rc = xfs_file_read(vol, ip, at, buf + at, left < WHOLE_READ_PIECE ? left : WHOLE_READ_PIECE, &got);
        if (rc != KERR_OK || got == 0) {
            return rc != KERR_OK ? rc : KERR_IO;
        }
        at += got;
        klock_let_others_in();
    }
    return KERR_OK;
}

static int read_whole_in(struct xfs *vol, const struct xfs_inode *ip, uint32_t limit,
                         uint8_t **out, uint32_t *size) {
    uint8_t *buf;
    int rc;
    if (ip->size > limit) {
        return KERR_FBIG;
    }
    /* Not zeroed: every byte is read into before anyone sees it, and a read
     * that stops short frees it. Zeroing a program's few megabytes was a
     * 6 ms hold of the kernel lock at every `execve` (plan K4). */
    buf = kmalloc(((uint32_t)ip->size) == 0 ? 1u : ((uint32_t)ip->size));
    if (buf == NULL) {
        return KERR_NOMEM;
    }
    rc = read_all_of(vol, ip, buf);
    if (rc != KERR_OK) {
        kfree(buf);
        return rc;
    }
    *out = buf;
    *size = (uint32_t)ip->size;
    return KERR_OK;
}

static int xfsmount_read_file_into_past_the_cache(const char *path, uint8_t *buf, uint32_t expected) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    if (vfs_resolve(path, &in) != NULL) {
        return KERR_NOTSUP;
    }
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = ip.size == expected ? read_all_of(vol, &ip, buf) : KERR_AGAIN;
    leave_volume(vol);
    return rc;
}

int xfsmount_read_file_into(const char *path, uint8_t *buf, uint32_t expected) {
    tell_the_cache_of_a_read(path); /* what programs wrote and the filesystem lacks, first */
    return xfsmount_read_file_into_past_the_cache(path, buf, expected);
}

static int xfsmount_read_file_past_the_cache(const char *path, uint32_t limit, uint8_t **out, uint32_t *size) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->read_file(m->self, in, limit, out, size);
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = read_whole_in(vol, &ip, limit, out, size);
    leave_volume(vol);
    return rc;
}

int xfsmount_read_file(const char *path, uint32_t limit, uint8_t **out, uint32_t *size) {
    tell_the_cache_of_a_read(path); /* what programs wrote and the filesystem lacks, first */
    return xfsmount_read_file_past_the_cache(path, limit, out, size);
}

/* A range of a mounted file whose filesystem reads only whole files: read it
 * and take the range. The mounts without `read_at` hold small generated
 * files, so the whole-file read is the honest cost rather than a waste. */
static int read_range_of_whole(const struct vfs_mount *m, const char *in, uint64_t off, void *buf,
                               uint32_t len, uint32_t *got) {
    uint8_t *bytes = NULL;
    uint32_t size = 0;
    int rc = m->ops->read_file(m->self, in, XFSMOUNT_RANGE_WHOLE_MAX, &bytes, &size);
    if (rc != KERR_OK) {
        return rc;
    }
    *got = off >= size ? 0u : (size - off < len ? (uint32_t)(size - off) : len);
    for (uint32_t i = 0; i < *got; i++) {
        ((uint8_t *)buf)[i] = bytes[off + i];
    }
    kfree(bytes);
    return KERR_OK;
}

/* The same range from this kernel's own XFS, in whatever pieces the
 * filesystem gives: a read may stop at an extent boundary. */
static int read_range_native(const char *path, uint64_t off, void *buf, uint32_t len,
                             uint32_t *got) {
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    tell_the_cache_of_a_read(path);
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    *got = 0;
    while (rc == KERR_OK && *got < len && off + *got < ip.size) {
        uint32_t n = 0;
        rc = xfs_file_read(vol, &ip, off + *got, (uint8_t *)buf + *got, len - *got, &n);
        if (rc == KERR_OK && n == 0) {
            break;
        }
        *got += n;
    }
    leave_volume(vol);
    return rc;
}

int xfsmount_read_path_at(const char *path, uint64_t off, void *buf, uint32_t len,
                          uint32_t *got) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    *got = 0;
    if (m == NULL) {
        return read_range_native(path, off, buf, len, got);
    }
    return m->ops->read_at != NULL ? m->ops->read_at(m->self, in, off, buf, len, got)
                                   : read_range_of_whole(m, in, off, buf, len, got);
}

/* ── where things lie on a volume ──────────────────────────────────────── */

/* A filesystem block as the volume's block number, groups laid end to end. */
static uint64_t along_the_volume(const struct xfs *vol, uint64_t fsb) {
    return (fsb >> vol->agblklog) * vol->agblocks + (fsb & ((1ull << vol->agblklog) - 1u));
}

/* The file's extents walked from its first block to its last, each run
 * handed to `out` (while there is room) and counted. */
static void gather_runs(const struct xfs *vol, const struct xfs_inode *ip, struct xfsmount_run *out, uint32_t room,
                        uint32_t *count) {
    uint64_t blocks = (seen_size(vol, ip) + vol->blocksize - 1u) >> vol->blocklog, last_end = 0;
    *count = 0;
    for (uint64_t off = 0; off < blocks;) {
        struct xfs_extent e;
        uint64_t at;
        if (xfs_bmap(vol, ip, off, &e) != KERR_OK || e.blockcount == 0) {
            off++; /* a hole: nothing lies there */
            continue;
        }
        at = along_the_volume(vol, e.startblock);
        if (*count != 0 && at == last_end && *count <= room) {
            out[*count - 1u].blocks += e.blockcount; /* it goes on where the last ended: one run */
        } else {
            if (*count < room) {
                out[*count] = (struct xfsmount_run){at, e.blockcount};
            }
            (*count)++;
        }
        last_end = at + e.blockcount;
        off = e.startoff + e.blockcount;
    }
}

int xfsmount_file_runs(const char *path, struct xfsmount_run *out, uint32_t room, uint32_t *count,
                       uint64_t *volume_blocks) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = vfs_resolve(path, &in) != NULL ? KERR_NOTSUP : enter_and_look_up(path, SHARED, &vol, &ip);
    *count = 0;
    if (rc != KERR_OK) {
        return rc;
    }
    *volume_blocks = vol->dblocks;
    if ((ip.mode & 0170000u) != 0100000u) {
        rc = (ip.mode & 0170000u) == 0040000u ? KERR_ISDIR : KERR_INVAL;
    } else {
        gather_runs(vol, &ip, out, room, count);
    }
    leave_volume(vol);
    return rc;
}

/* The first block of part `i` when the volume is cut into `cells` parts. */
static uint64_t first_block_of(const struct xfs *vol, uint32_t i, uint32_t cells) {
    return ((uint64_t)i * vol->dblocks + cells - 1u) / cells;
}

int xfsmount_expect_size(const char *path, uint64_t bytes) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = vfs_resolve(path, &in) != NULL ? KERR_NOTSUP : enter_and_look_up(path, EXCLUSIVE, &vol, &ip);
    if (rc == KERR_OK) {
        xfs_expect_size(vol, ip.ino, bytes);
        leave_volume(vol);
    }
    return rc;
}

/* What a walk of the free extents adds up: the free blocks of each part. */
struct free_count {
    const struct xfs *vol;
    uint32_t *free_in;
    uint32_t cells;
};

static int count_a_free_extent(void *self, uint32_t agno, uint32_t start, uint32_t count) {
    struct free_count *f = self;
    uint64_t at = (uint64_t)agno * f->vol->agblocks + start, end = at + count;
    while (at < end) {
        uint64_t cell = at * f->cells / f->vol->dblocks;
        uint64_t cell_end = first_block_of(f->vol, (uint32_t)cell + 1u, f->cells);
        uint64_t upto = cell_end < end && cell_end > at ? cell_end : end;
        f->free_in[cell < f->cells ? cell : f->cells - 1u] += (uint32_t)(upto - at);
        at = upto;
    }
    return KERR_OK;
}

int xfsmount_space_map(const char *path, uint8_t *level, uint32_t cells, uint64_t *volume_blocks) {
    const char *in = NULL, *within = NULL;
    struct xfs *vol = cells != 0 && vfs_resolve(path, &in) == NULL ? enter_path(path, &within, SHARED) : NULL;
    struct free_count f = {.vol = vol, .cells = cells};
    int rc = KERR_OK;
    if (vol == NULL) {
        return cells == 0 ? KERR_INVAL : KERR_NOTSUP;
    }
    f.free_in = kzalloc((uint64_t)cells * sizeof f.free_in[0]);
    rc = f.free_in == NULL ? KERR_NOMEM : KERR_OK;
    for (uint32_t agno = 0; rc == KERR_OK && agno < vol->agcount; agno++) {
        rc = xfs_free_extents_each(vol, agno, count_a_free_extent, &f);
    }
    for (uint32_t i = 0; rc == KERR_OK && i < cells; i++) {
        /* A part's blocks by the bounds the count above used: block b is in part b * cells / dblocks,
         * so part i begins at the first block at or past i * dblocks / cells. */
        uint64_t size = first_block_of(vol, i + 1u, cells) - first_block_of(vol, i, cells);
        uint64_t used = size > f.free_in[i] ? size - f.free_in[i] : 0;
        level[i] = (uint8_t)(size == 0 ? 0 : (used * 9u + size - 1u) / size); /* any use at all shows */
    }
    *volume_blocks = vol->dblocks;
    kfree(f.free_in);
    leave_volume(vol);
    return rc;
}

void xfsmount_lookup_counts(uint64_t *hashed, uint64_t *walked) {
    *hashed = fs.hash_lookups;
    *walked = fs.walked_lookups;
}

void xfsmount_single_group(bool on) {
    fs.single_group = on;
}

uint64_t xfsmount_alloc_other_group(void) {
    return fs.alloc_other_group;
}

uint64_t xfsmount_inode_chunks_added(void) {
    return fs.inode_chunks_added;
}

void xfsmount_growth_counts(uint64_t *to_block, uint64_t *to_leaf, uint64_t *to_node,
                            uint64_t *data_blocks) {
    *to_block = fs.grew_to_block;
    *to_leaf = fs.grew_to_leaf;
    *to_node = fs.grew_to_node;
    *data_blocks = fs.dir_blocks_added;
}

uint64_t xfsmount_leaf_splits(void) {
    return fs.leaf_splits;
}

uint64_t xfsmount_attrs_to_leaf(void) {
    return fs.attrs_to_leaf;
}

/* ── files by inode, for the page cache (kernel/pagecache.h) ───────────── */

static const struct xfsmount_cache_hooks *cache_hooks;

void xfsmount_set_cache_hooks(const struct xfsmount_cache_hooks *hooks) {
    cache_hooks = hooks;
}

/* A file's length as programs see it: the cache's when it holds the file. */
static uint64_t seen_size(const struct xfs *vol, const struct xfs_inode *ip) {
    uint64_t size = ip->size;
    if (cache_hooks != NULL) {
        (void)cache_hooks->size(vol_key(vol), ip->ino, &size);
    }
    return size;
}

/* Tells the cache that the regular file at `path` is about to be written or
 * cut by path (`removing` false) or to lose this name (true). **Before the
 * volume is entered**: the cache writes its dirty pages to the file in
 * answer, which enters the volume itself. */
static void tell_the_cache(const char *path, bool removing) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    uint64_t ino;
    uint32_t nlink;
    if (cache_hooks == NULL || vfs_resolve(path, &in) != NULL ||
        enter_and_look_up(path, SHARED, &vol, &ip) != KERR_OK) {
        return;
    }
    ino = (ip.mode & 0170000u) == 0100000u ? ip.ino : 0u;
    nlink = ip.nlink;
    leave_volume(vol);
    if (ino != 0 && removing) {
        cache_hooks->removing(vol_key(vol), ino, nlink);
    } else if (ino != 0) {
        cache_hooks->changing(vol_key(vol), ino);
    }
}

/* Tells the cache that the file at `path` is about to be read from the
 * filesystem, past the cache: it writes what programs wrote there first.
 * Costs a look-up, so only when the cache says it holds something unwritten. */
static void tell_the_cache_of_a_read(const char *path) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    uint64_t ino;
    if (cache_hooks == NULL || !cache_hooks->behind() || vfs_resolve(path, &in) != NULL ||
        enter_and_look_up(path, SHARED, &vol, &ip) != KERR_OK) {
        return;
    }
    ino = ip.ino;
    leave_volume(vol);
    cache_hooks->reading(vol_key(vol), ino);
}

/* The volume a key names, entered, and the inode: as `enter_and_look_up`. */
static __attribute__((noinline)) int enter_ino(uint64_t volume, uint64_t ino, bool exclusive,
                                               struct xfs **vol, struct xfs_inode *ip) {
    int rc;
    *vol = enter_volume_for((struct xfs *)(uintptr_t)volume, exclusive, false);
    rc = *vol == NULL ? KERR_NODEV : xfs_inode_read(*vol, ino, ip);
    if (rc == KERR_OK && (ip->mode & 0170000u) != 0100000u) {
        rc = KERR_NOENT; /* freed, or the number is somebody else's by now */
    }
    if (rc != KERR_OK) {
        leave_volume(*vol);
        *vol = NULL;
    }
    return rc;
}

int xfsmount_ino_size(uint64_t volume, uint64_t ino, uint64_t *size) {
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_ino(volume, ino, SHARED, &vol, &ip);
    if (rc == KERR_OK) {
        *size = ip.size;
        leave_volume(vol);
    }
    return rc;
}

int xfsmount_ino_read(uint64_t volume, uint64_t ino, uint64_t off, void *buf, uint32_t len, uint32_t *got) {
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_ino(volume, ino, SHARED, &vol, &ip);
    *got = 0;
    while (rc == KERR_OK && *got < len && off + *got < ip.size) {
        uint32_t n = 0;
        rc = xfs_file_read(vol, &ip, off + *got, (uint8_t *)buf + *got, len - *got, &n);
        if (rc == KERR_OK && n == 0) {
            break;
        }
        *got += n;
    }
    leave_volume(vol);
    return rc;
}

/* Volumes with changes the device has not been told to keep: what the next
 * checkpoint writes. */
#define BEHIND_MAX 8u
static struct xfs *behind[BEHIND_MAX];

static void note_behind(struct xfs *vol) {
    for (uint32_t i = 0; i < BEHIND_MAX; i++) {
        if (behind[i] == vol || behind[i] == NULL) {
            behind[i] = vol;
            return;
        }
    }
}

static bool write_through;

void xfsmount_write_through(bool on) {
    write_through = on;
}

/* **An operation returns once its transaction is in the log; the device has
 * it at the next checkpoint** (plan K6.5): the flusher's within 2 s
 * (kernel/filepages.h), an `fsync`'s or a `sync`'s at once. Every block an
 * operation changes is in its transaction (core/xfs/xfs_txn.c), so a power
 * cut before the checkpoint is replayed to the operation whole or not at
 * all; until that was so (2026-12-25) each operation checkpointed here before
 * it returned. `minikern.writethrough` still does. Called with `vol` entered
 * exclusive. */
static int settle_later(struct xfs *vol) {
    if (write_through) {
        return xfs_flush(vol);
    }
    note_behind(vol);
    return KERR_OK;
}

/* A filesystem step as the kernel lock's tag (klock.h); the caller's own when the steps are over. */
static uint64_t tag_before_the_steps;
static bool in_steps;

/* The cycles each of the filesystem's steps took, for `/proc/kcost`. */
static uint32_t step_timed;
static uint64_t step_since;

static void time_the_step(uint32_t step) {
    static const uint8_t slot[16] = {0, KCOST_CHECKPOINT, KCOST_SPARE_B, KCOST_SPARE_B, KCOST_SPARE_B, KCOST_SPARE_C, KCOST_SPARE_C,
                                     KCOST_SPARE_C, KCOST_SPARE_B, KCOST_TXN_SEAL, KCOST_TXN_LOG, KCOST_TXN_PUT, KCOST_SPARE_A,
                                     KCOST_WRITE_ENTER, KCOST_WRITE_LOOKUP, KCOST_WRITE_LEAVE};
    uint64_t now = kcost_now();
    if (step_timed != 0u && step_timed < 16u) {
        kcost_add(slot[step_timed], now - step_since);
    }
    step_timed = step;
    step_since = now;
}

static void tag_the_step(uint32_t step) {
    time_the_step(step);
    if (step == XFS_STEP_NONE) {
        if (in_steps) {
            klock_tag(tag_before_the_steps);
        }
        in_steps = false;
        return;
    }
    if (!in_steps) {
        tag_before_the_steps = klock_tag_now();
        in_steps = true;
    }
    klock_tag(KLOCK_TAG_XFS_STEP + step);
}

int xfsmount_ino_write(uint64_t volume, uint64_t ino, uint64_t off, const void *buf, uint32_t len) {
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    uint32_t put = 0;
    int rc;
    xfs_set_step_hook(tag_the_step);
    klock_tag(KLOCK_TAG_FILE_STEP + 1u); /* entering the volume and reading the inode */
    rc = enter_ino(volume, ino, EXCLUSIVE, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_file_write(vol, &ip, off, buf, len, &put);
    if (rc == KERR_OK) {
        note_behind(vol);
        rc = put == len ? KERR_OK : KERR_IO;
    }
    leave_volume(vol);
    return rc;
}

int xfsmount_ino_truncate(uint64_t volume, uint64_t ino, uint64_t size) {
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_ino(volume, ino, EXCLUSIVE, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_truncate(vol, &ip, size, now_seconds());
    if (rc == KERR_OK) {
        note_behind(vol);
    }
    leave_volume(vol);
    return rc;
}

int xfsmount_checkpoint(void) {
    int first = KERR_OK;
    for (uint32_t i = 0; i < BEHIND_MAX; i++) {
        struct xfs *vol = enter_volume_for(behind[i], EXCLUSIVE, false); /* a checkpoint changes no name */
        int rc;
        xfs_set_step_hook(tag_the_step);
        rc = vol != NULL ? xfs_flush(vol) : KERR_OK;
        behind[i] = NULL; /* an unmounted one has been put down by its unmount */
        leave_volume(vol);
        first = first == KERR_OK ? rc : first;
    }
    return first;
}

int xfsmount_force_log(void) {
    int first = KERR_OK;
    xfs_set_step_hook(tag_the_step);
    for (uint32_t i = 0; i < BEHIND_MAX; i++) {
        struct xfs *vol = enter_volume_for(behind[i], EXCLUSIVE, false);
        int rc = vol != NULL ? xfs_force_log(vol) : KERR_OK; /* still behind: the flusher's checkpoint closes the log */
        leave_volume(vol);
        first = first == KERR_OK ? rc : first;
    }
    return first;
}

bool xfsmount_is_behind(void) {
    return behind[0] != NULL;
}

/* ── writing ───────────────────────────────────────────────────────────── */

/* What goes in a timestamp, given that this board has no clock.
 *
 * **The clock arrived, and this is the line that changed.** It used to read
 * seconds since boot, with a note that the board has no RTC and that files
 * would therefore be dated 1970 — true, and it stopped being the only
 * option. The board has no clock of its own, but the network has one, and
 * `minikern.time=<unix seconds>` sets the epoch at boot; the monotonic
 * counter carries it from there. Without that option this still returns
 * seconds since boot, and `wallclock_is_real()` is how a caller that must
 * not act on a guessed date tells which it has. */
static uint64_t now_seconds(void) {
    return wallclock_seconds();
}

/* The filesystem's wall-clock port.
 *
 * Two functions rather than one, because the filesystem needs to know not
 * only what time it is but **whether to believe it**: a quota's grace
 * deadline is a wall-clock time written to disk, and comparing it against
 * seconds-since-boot would expire every grace period instantly on a board
 * with no real clock. */
static uint64_t clock_seconds(void *self) {
    (void)self;
    return wallclock_seconds();
}

static bool clock_is_real(void *self) {
    (void)self;
    return wallclock_is_real();
}

static const struct xfs_clock the_clock = {
    .seconds = clock_seconds,
    .is_real = clock_is_real,
    .self = NULL,
};

const struct xfs_clock *xfsmount_clock(void) {
    return &the_clock;
}

/* The mounted filesystem, for reporting things only it knows. Read-only to
 * the caller by convention: nothing outside this file mounts or unmounts.
 *
 * (This was inserted between `now_seconds` and its own documentation, which
 * left that comment describing the wrong function. Comments belong to the
 * thing below them, and an insertion has to look at what it is splitting.) */
const struct xfs *xfsmount_fs(void) {
    return &fs;
}

/* The root directory, which is what the write operations act in.
 *
 * Read fresh each time rather than kept: every operation that adds or
 * removes an entry changes the directory's inode, and a cached copy would
 * be the shape it had before. */
static int root_inode(struct xfs_inode *out) {
    if (!mounted) {
        return KERR_NODEV;
    }
    return xfs_path_lookup(&fs, "/", out);
}

bool xfsmount_writable(void) {
    return mounted && xfs_writable(&fs);
}

static uint32_t name_length(const char *name) {
    uint32_t n = 0;
    while (name[n] != '\0') {
        n++;
    }
    return n;
}

static int create_in_root(const char *name, uint16_t mode) {
    struct xfs_inode root;
    uint64_t ino = 0;
    int rc = root_inode(&root);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_create(&fs, &root, name, name_length(name), mode, now_seconds(), &ino);
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

static __attribute__((noinline)) int write_in_root(const char *name, uint64_t off,
                                                   const void *buf, uint32_t len) {
    struct xfs_inode root, ip;
    uint64_t ino = 0;
    uint32_t put = 0;
    int rc = root_inode(&root);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(&fs, &root, name, name_length(name), &ino);
    rc = rc != KERR_OK ? rc : xfs_inode_read(&fs, ino, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_file_write(&fs, &ip, off, buf, len, &put);
    if (rc == KERR_OK && put != len) {
        /* **Say how short.** "A short write with no reason" was the whole
         * of this message, and a reader who meets it learns only that the
         * numbers disagreed — not which way, which is the first thing that
         * narrows it. */
        kprintf("xfs: short write to %s: %u of %u byte(s) at %llu\n", name, put, len,
                (unsigned long long)off);
        return KERR_IO;
    }
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

static __attribute__((noinline)) int read_at_in_root(const char *name, uint64_t off, void *buf,
                                                     uint32_t len) {
    struct xfs_inode root, ip;
    uint64_t ino = 0;
    uint32_t got = 0;
    int rc = root_inode(&root);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(&fs, &root, name, name_length(name), &ino);
    rc = rc != KERR_OK ? rc : xfs_inode_read(&fs, ino, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_file_read(&fs, &ip, off, buf, len, &got);
    return rc != KERR_OK ? rc : (got == len ? KERR_OK : KERR_IO);
}

/* The inode a name in the root directory refers to, for the attribute
 * calls below — all of which act on an inode rather than a path, because
 * that is the shape the filesystem's own interface takes. */
static int inode_for(const char *name, struct xfs_inode *ip) {
    struct xfs_inode root;
    uint64_t ino = 0;
    int rc = root_inode(&root);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(&fs, &root, name, name_length(name), &ino);
    return rc != KERR_OK ? rc : xfs_inode_read(&fs, ino, ip);
}

static __attribute__((noinline)) int attr_set_in_root(const char *name, const char *attr,
                                                      const void *value, uint32_t valuelen) {
    struct xfs_inode ip;
    int rc = inode_for(name, &ip);
    rc = rc != KERR_OK ? rc
                       : xfs_attr_set(&fs, &ip, attr, name_length(attr), value, valuelen,
                                      now_seconds());
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

static __attribute__((noinline)) int attr_get_in_root(const char *name, const char *attr,
                                                      void *out, uint32_t room,
                                                      uint32_t *valuelen) {
    struct xfs_inode ip;
    int rc = inode_for(name, &ip);
    return rc != KERR_OK ? rc
                         : xfs_attr_get(&fs, &ip, attr, name_length(attr), out, room,
                                        valuelen);
}

static int attr_remove_in_root(const char *name, const char *attr) {
    struct xfs_inode ip;
    int rc = inode_for(name, &ip);
    rc = rc != KERR_OK ? rc
                       : xfs_attr_remove(&fs, &ip, attr, name_length(attr), now_seconds());
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

static int attr_list_in_root(const char *name, xfs_attr_fn fn, void *self) {
    struct xfs_inode ip;
    int rc = inode_for(name, &ip);
    return rc != KERR_OK ? rc : xfs_attr_list(&fs, &ip, fn, self);
}

static int link_in_root(const char *existing, const char *newname) {
    struct xfs_inode root;
    uint64_t ino = 0;
    int rc = root_inode(&root);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(&fs, &root, existing, name_length(existing), &ino);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_link(&fs, &root, newname, name_length(newname), ino, now_seconds());
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

static int rename_in_root(const char *from, const char *to) {
    struct xfs_inode root;
    int rc = root_inode(&root);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_rename(&fs, &root, from, name_length(from), &root, to, name_length(to),
                    now_seconds());
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

static int unlink_in_root(const char *name) {
    struct xfs_inode root;
    int rc = root_inode(&root);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_unlink(&fs, &root, name, name_length(name), now_seconds());
    return rc != KERR_OK ? rc : xfs_flush(&fs);
}

/* Removes a name anywhere, not only in the root.
 *
 * `xfsmount_unlink` takes a name and resolves it in `/`, which is all the
 * write self-test ever needed. A path needs its parent found first, so the
 * final component is split off and the rest is looked up — and the split is
 * on the **last** separator, because every component before it is the
 * directory.
 *
 * **It removes a broken directory too.** `/var` on the operator's card has
 * mode 0 — the inode's mode was never written while its parent's entry says
 * it is a directory — so `xfs_is_dir` says no and `xfs_unlink` will take it,
 * which is exactly what is wanted for clearing it. A *correct* directory is
 * refused by `xfs_unlink` with `EISDIR`, which is right: removing one is
 * `rmdir`, and this is not it. */
static int remove_path(const char *path, bool directory);
static int split_parent(const char *within, char *dir, uint32_t dirmax, const char **leaf);
static int dir_and_leaf(struct xfs *vol, const char *within, char *dir, uint32_t dirmax,
                        const char **leaf, uint32_t *namelen);

int xfsmount_unlink_path(const char *path) {
    KCOST_VOID(KCOST_UNLINK_TELL_CACHE, tell_the_cache(path, true));
    KCOST_VOID(KCOST_UNLINK_ABOUT_TO_CHANGE, about_to_change(path));
    return remove_path(path, false);
}

/* rmdir(2) by path: the XFS directory must be empty (`xfs_rmdir`); another
 * filesystem's unlink removes an empty directory itself. */
int xfsmount_rmdir_path(const char *path) {
    return remove_path(path, true);
}

/* The removal on `vol`, entered: the parent looked up, the name removed,
 * the volume flushed. */
static int remove_in(struct xfs *vol, const char *within, bool directory) {
    struct xfs_inode dir;
    char parent[256];
    const char *leaf = NULL;
    uint32_t len;
    int rc = split_parent(within, parent, sizeof parent, &leaf);
    rc = rc != KERR_OK ? rc : KCOST(KCOST_UNLINK_LOOKUP, look_up_held(vol, parent, &dir));
    if (rc != KERR_OK) {
        return rc;
    }
    len = name_length(leaf);
    forget_the_name(vol, parent, leaf); /* before the name goes, and again after: nothing kept of it either way */
    rc = directory ? xfs_rmdir(vol, &dir, leaf, len, now_seconds())
                   : KCOST(KCOST_UNLINK_XFS, xfs_unlink(vol, &dir, leaf, len, now_seconds()));
    if (rc == KERR_OK && !directory) {
        keep_the_name_now(vol, parent, leaf, 0); /* gone: the next to ask is told so without a search */
    } else {
        forget_the_name(vol, parent, leaf);
    }
    return rc != KERR_OK ? rc : KCOST(KCOST_UNLINK_SETTLE, settle_later(vol));
}

static int remove_path(const char *path, bool directory) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->unlink(m->self, in);
    }
    const char *within = NULL;
    struct xfs *vol = KCOST(KCOST_UNLINK_ENTER, enter_path_keeping_names(path, &within));
    int rc = vol == NULL ? KERR_NODEV : remove_in(vol, within, directory);
    KCOST_VOID(KCOST_UNLINK_LEAVE, leave_volume(vol));
    return rc;
}

static __attribute__((noinline)) int inode_of_in_root(const char *name, uint64_t *ino,
                                                      uint32_t *nlink) {
    struct xfs_inode root, ip;
    int rc = root_inode(&root);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(&fs, &root, name, name_length(name), ino);
    rc = rc != KERR_OK ? rc : xfs_inode_read(&fs, *ino, &ip);
    if (rc == KERR_OK) {
        *nlink = ip.nlink;
    }
    return rc;
}

static __attribute__((noinline)) int fork_shape_in_root(const char *name, uint32_t *extents,
                                                        uint32_t *root_level) {
    struct xfs_inode root, ip;
    uint64_t ino = 0;
    int rc = root_inode(&root);
    rc = rc != KERR_OK ? rc : xfs_dir_lookup(&fs, &root, name, name_length(name), &ino);
    rc = rc != KERR_OK ? rc : xfs_inode_read(&fs, ino, &ip);
    if (rc == KERR_OK) {
        *extents = ip.nextents;
        *root_level =
            ip.format == XFS_DINODE_FMT_BTREE ? (uint32_t)ip.fork[0] << 8 | ip.fork[1] : 0;
    }
    return rc;
}

static void root_shape_in_root(void) {
    struct xfs_inode root;
    int rc = root_inode(&root);
    if (rc != KERR_OK) {
        kprintf("xfs: the root will not read (rc %d)\n", rc);
        return;
    }
    kprintf("xfs: root mode %u format %u size %llu nextents %u nblocks %llu\n", root.mode,
            root.format, (unsigned long long)root.size, root.nextents,
            (unsigned long long)root.nblocks);
}

/* ── the root-relative calls, entered ───────────────────────────────────
 *
 * Each enters the root filesystem for the whole of its `_in_root` body:
 * exclusive to change it, and for attribute reads (static scratch, xfs.h);
 * shared to read. The bodies holding two inodes are `noinline`: inlined into a
 * wrapper they crossed the 1 KiB frame limit. */

int xfsmount_create(const char *name, uint16_t mode) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : create_in_root(name, mode);
    leave_volume(vol);
    return rc;
}

int xfsmount_write(const char *name, uint64_t off, const void *buf, uint32_t len) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : write_in_root(name, off, buf, len);
    leave_volume(vol);
    return rc;
}

int xfsmount_read_at(const char *name, uint64_t off, void *buf, uint32_t len) {
    struct xfs *vol = enter_root(SHARED);
    int rc = vol == NULL ? KERR_NODEV : read_at_in_root(name, off, buf, len);
    leave_volume(vol);
    return rc;
}

int xfsmount_attr_set(const char *name, const char *attr, const void *value,
                      uint32_t valuelen) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : attr_set_in_root(name, attr, value, valuelen);
    leave_volume(vol);
    return rc;
}

int xfsmount_attr_get(const char *name, const char *attr, void *out, uint32_t room,
                      uint32_t *valuelen) {
    struct xfs *vol = enter_root(EXCLUSIVE); /* static fork buffers: alone */
    int rc = vol == NULL ? KERR_NODEV : attr_get_in_root(name, attr, out, room, valuelen);
    leave_volume(vol);
    return rc;
}

int xfsmount_attr_remove(const char *name, const char *attr) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : attr_remove_in_root(name, attr);
    leave_volume(vol);
    return rc;
}

int xfsmount_attr_list(const char *name, xfs_attr_fn fn, void *self) {
    struct xfs *vol = enter_root(EXCLUSIVE); /* static fork buffers: alone */
    int rc = vol == NULL ? KERR_NODEV : attr_list_in_root(name, fn, self);
    leave_volume(vol);
    return rc;
}

int xfsmount_link(const char *existing, const char *newname) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : link_in_root(existing, newname);
    leave_volume(vol);
    return rc;
}

int xfsmount_rename(const char *from, const char *to) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : rename_in_root(from, to);
    leave_volume(vol);
    return rc;
}

int xfsmount_unlink(const char *name) {
    struct xfs *vol = enter_root(EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : unlink_in_root(name);
    leave_volume(vol);
    return rc;
}

int xfsmount_inode_of(const char *name, uint64_t *ino, uint32_t *nlink) {
    struct xfs *vol = enter_root(SHARED);
    int rc = vol == NULL ? KERR_NODEV : inode_of_in_root(name, ino, nlink);
    leave_volume(vol);
    return rc;
}

int xfsmount_fork_shape(const char *name, uint32_t *extents, uint32_t *root_level) {
    struct xfs *vol = enter_root(SHARED);
    int rc = vol == NULL ? KERR_NODEV : fork_shape_in_root(name, extents, root_level);
    leave_volume(vol);
    return rc;
}

void xfsmount_root_shape(void) {
    struct xfs *vol = enter_root(SHARED);
    root_shape_in_root();
    leave_volume(vol);
}

/* The longest path `mkdir -p` takes: the syscall layer's. One bound for the
 * name and the prefix — the prefix had 160 bytes for components accepted up
 * to 255, and its terminator was written past its end for a component that
 * started after byte 160. */
#define MKDIR_PATH_MAX 256u

/* One component of `within` — bytes [start, start + n) — made a directory
 * unless one is there. The parent is looked up by name rather than carried as
 * an inode across a creation that may have rewritten it. */
static int ensure_component(struct xfs *vol, const char *within, uint32_t start, uint32_t n) {
    struct xfs_inode here;
    char full[MKDIR_PATH_MAX];
    uint64_t ino = 0;
    int rc;
    xfs_copy_bytes((uint8_t *)full, (const uint8_t *)within, start + n);
    full[start + n] = '\0';
    if (xfs_path_lookup(vol, full, &here) == KERR_OK) {
        /* **Already there — but it has to be a directory**: a file in its
         * place used to be skipped, and the next component failed with
         * `ENOTDIR`, an error about the parent reported against the child. */
        return xfs_is_dir(&here) ? KERR_OK : KERR_NOTDIR;
    }
    /* The parent is everything before this component **without the
     * separator** (`/var/`, not `/var`, was looked up once); the root stays
     * `/`, whose slash is the only one that is part of the name. */
    full[start > 1u ? start - 1u : 1u] = '\0';
    rc = xfs_path_lookup(vol, start == 0 ? "/" : full, &here);
    if (rc != KERR_OK) {
        return rc;
    }
    /* The wall clock, as for a file: a literal 0 here left every new
     * directory, and its parent's mtime/ctime, at 1970 (found 2026-12-18). */
    rc = xfs_mkdir(vol, &here, within + start, n, now_seconds(), &ino);
    if (rc != KERR_OK) {
        /* Which component, and what the parent looked like: the caller sees
         * one errno for the whole path. */
        kprintf("mkdir: \"%.*s\" under parent mode %06o format %u: rc %d\n", (int)n,
                within + start, here.mode, here.format, rc);
    }
    return rc;
}

/* Makes `path` a directory, and every directory above it.
 *
 * **Each component in turn, because `mkdir` makes one.** `/var/log` on a
 * filesystem with neither needs two, and a caller that had to know that
 * would be doing this loop itself. An existing component is not an error —
 * that is what makes this safe to call on every boot. This is the body on
 * `vol`, entered. */
static int mkdir_p_in(struct xfs *vol, const char *within) {
    uint32_t at = 0;
    while (within[at] != '\0') {
        uint32_t start;
        uint32_t n = 0;
        int rc;
        while (within[at] == '/') {
            at++;
        }
        start = at;
        while (within[at + n] != '\0' && within[at + n] != '/') {
            n++;
        }
        if (n == 0) {
            break;
        }
        at += n;
        if (start + n >= MKDIR_PATH_MAX) {
            return KERR_NAMETOOLONG;
        }
        rc = ensure_component(vol, within, start, n);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    return settle_later(vol);
}

int xfsmount_mkdir_p(const char *path) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->mkdir_p(m->self, in);
    }
    const char *within = NULL;
    struct xfs *vol = enter_path(path, &within, EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : mkdir_p_in(vol, within);
    leave_volume(vol);
    return rc;
}

/* The inode a path names, on a frame of its own: the kernel's frame limit
 * allows one inode a function. */
static __attribute__((noinline)) int ino_at(struct xfs *vol, const char *within, uint64_t *ino) {
    struct xfs_inode here;
    int rc = xfs_path_lookup(vol, within, &here);
    *ino = rc == KERR_OK ? here.ino : 0;
    return rc;
}

/* Whether a directory can be made at `within`: nothing has the name, and
 * what is above it is there. */
static int name_is_free(struct xfs *vol, const char *within) {
    char dir[MKDIR_PATH_MAX];
    const char *leaf = NULL;
    uint64_t ino = 0;
    int rc = ino_at(vol, within, &ino);
    if (rc != KERR_NOENT) {
        return rc == KERR_OK ? KERR_EXIST : rc;
    }
    rc = split_parent(within, dir, sizeof dir, &leaf);
    return rc != KERR_OK ? rc : ino_at(vol, dir, &ino);
}

/* The same question of a filesystem that is not XFS, asked by path. */
static int mkdir_elsewhere(const struct vfs_mount *m, const char *path, const char *in) {
    char dir[MKDIR_PATH_MAX];
    const char *leaf = NULL;
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    int rc = xfsmount_stat_full(path, &mode, &size, &nlink);
    if (rc != KERR_NOENT) {
        return rc == KERR_OK ? KERR_EXIST : rc;
    }
    rc = split_parent(path, dir, sizeof dir, &leaf);
    rc = rc != KERR_OK ? rc : xfsmount_stat_full(dir, &mode, &size, &nlink);
    return rc != KERR_OK ? rc : m->ops->mkdir_p(m->self, in);
}

/* A new directory's mode, where the filesystem keeps one. */
static int set_new_mode(const char *path, uint32_t mode) {
    int rc = xfsmount_chmod_path(path, mode);
    return rc == KERR_PERM || rc == KERR_NOTSUP ? KERR_OK : rc;
}

int xfsmount_mkdir(const char *path, uint32_t mode) {
    const char *in = NULL, *within = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    struct xfs *vol;
    int rc;
    if (m != NULL) {
        rc = mkdir_elsewhere(m, path, in);
        return rc != KERR_OK ? rc : set_new_mode(path, mode);
    }
    vol = enter_path(path, &within, EXCLUSIVE);
    rc = vol == NULL ? KERR_NODEV : name_is_free(vol, within);
    rc = rc != KERR_OK ? rc : mkdir_p_in(vol, within);
    leave_volume(vol);
    return rc != KERR_OK ? rc : set_new_mode(path, mode);
}

/* Writes `len` bytes at `off` into `dir/leaf`, creating the file if it is
 * not there.
 *
 * **Write-through, so a descriptor does not have to hold the whole file.**
 * The first writable `openat` buffered everything and committed on close,
 * which meant a 16 MiB allocation per open descriptor — absurd for pushing a
 * binary, and it wedged the service after one file. An offset-taking writer
 * already existed; it was only root-relative, which is why it was not used.
 *
 * `put != len` is reported as an I/O error **with the numbers**, because a
 * short write that says only "it failed" leaves the next reader unable to
 * tell a full disk from a bad offset. */
/* The leaf's inode number inside `dir`, created if it is not there.
 *
 * **Its own frame, never inlined**, because it holds the directory's inode
 * and its caller holds the file's: two on one frame is 960 bytes before any
 * locals, and the limit every function here is held to is 1 KiB. This is the
 * fourth place in this tree where that split was needed, and the rule has
 * settled into a shape — a function holds *one* inode and hands its caller a
 * number. */
__attribute__((noinline)) static int find_or_make_leaf_as(struct xfs *vol, const char *within, const char *leaf,
                                                           uint32_t permissions, xfsmount_may_fn may_add, bool *made,
                                                           uint64_t *ino) {
    uint32_t leaflen = name_length(leaf);
    struct xfs_inode parent;
    int rc = look_up_held(vol, within[0] == '\0' ? "/" : within, &parent);
    if (rc != KERR_OK) {
        return rc;
    }
    if (!xfs_is_dir(&parent)) {
        return KERR_NOTDIR;
    }
    rc = xfs_dir_lookup(vol, &parent, leaf, leaflen, ino);
    if (rc == KERR_NOENT && may_add != NULL && !may_add(parent.uid, parent.gid, parent.mode)) {
        return KERR_ACCES; /* asked of the directory this call has in hand: no walk of the path to ask it first */
    }
    if (rc == KERR_NOENT) {
        rc = xfs_create(vol, &parent, leaf, leaflen, 0100000u | (permissions & 07777u), now_seconds(), ino);
        *made = rc == KERR_OK;
    }
    return rc;
}

/* **A new file made whole in one transaction**: there with the mode its creator asked for and nothing in it,
 * or not there at all (the file-operations investigation, 2027-01-01; Matt: "This should be 1 transaction...
 * If there is a power cut in between ... we just created file that do not have mode applied"). An `open` that
 * creates used to be three: the file made with a default mode, then truncated though it was new and empty,
 * then given its mode. `*made` says whether this call made it; a file that was there already is left as it
 * is, for the caller to treat as an existing file. KERR_NOTSUP for a path that is not on this kernel's XFS. */
int xfsmount_make_file(const char *dir, const char *leaf, uint32_t permissions, xfsmount_may_fn may_add, bool *made,
                       struct xfsmount_made *what) {
    const char *in = NULL, *within = NULL;
    struct xfs *vol;
    uint64_t ino = 0;
    int rc;
    *made = false;
    *what = (struct xfsmount_made){0};
    if (vfs_resolve(dir, &in) != NULL) {
        return KERR_NOTSUP;
    }
    vol = enter_path_keeping_names(dir, &within);
    rc = vol == NULL ? KERR_NODEV : find_or_make_leaf_as(vol, within, leaf, permissions, may_add, made, &ino);
    if (vol != NULL && rc == KERR_OK && *made) {
        keep_the_name_now(vol, within, leaf, ino); /* what was kept of the name said it was not there */
    } else if (vol != NULL) {
        forget_the_name(vol, within, leaf);
    }
    if (rc == KERR_OK && *made) {
        *what = (struct xfsmount_made){.volume = vol_key(vol), .ino = ino};
    }
    rc = rc != KERR_OK ? rc : settle_later(vol);
    leave_volume(vol);
    return rc;
}

/* One write through `xfsmount_write_at` or `xfsmount_write_into`. */
struct leaf_write {
    const char *dir; /* as the caller named it: the message names it so */
    const char *leaf;
    uint64_t off;
    const void *bytes;
    uint32_t len;
};

/* The write on `vol`, entered: the leaf found or made, written, flushed. */
static int write_leaf_in(struct xfs *vol, const char *within, const struct leaf_write *w) {
    struct xfs_inode file;
    uint64_t ino = 0;
    uint32_t put = 0;
    bool made = false;
    int rc = KCOST(KCOST_WRITE_XFS, find_or_make_leaf_as(vol, within, w->leaf, create_permissions(0666u), NULL, &made, &ino));
    if (made || rc != KERR_OK) {
        forget_the_name(vol, within, w->leaf);
    }
    rc = rc != KERR_OK ? rc : xfs_inode_read(vol, ino, &file);
    if (rc != KERR_OK) {
        return rc;
    }
    if (w->len == 0) {
        return settle_later(vol); /* an empty file still exists */
    }
    rc = xfs_file_write(vol, &file, w->off, w->bytes, w->len, &put);
    if (rc == KERR_OK && put != w->len) {
        kprintf("xfs: short write to %s/%s: %u of %u byte(s) at %llu\n", w->dir, w->leaf, put,
                w->len, (unsigned long long)w->off);
        return KERR_IO;
    }
    return rc != KERR_OK ? rc : settle_later(vol);
}

/* The cache is told that the kernel writes dir/leaf by path. */
static void tell_the_cache_of_leaf(const struct leaf_write *w) {
    char *path = cache_hooks != NULL ? kzalloc(XFSMOUNT_JOINED_MAX) : NULL;
    uint32_t at = 0;
    if (path == NULL) {
        return;
    }
    for (uint32_t i = 0; w->dir[i] != '\0' && at + 2u < XFSMOUNT_JOINED_MAX; i++) {
        path[at++] = w->dir[i];
    }
    if (at == 0 || path[at - 1u] != '/') {
        path[at++] = '/';
    }
    for (uint32_t i = 0; w->leaf[i] != '\0' && at + 1u < XFSMOUNT_JOINED_MAX; i++) {
        path[at++] = w->leaf[i];
    }
    path[at] = '\0';
    tell_the_cache(path, false);
    kfree(path);
}

static int write_leaf(const struct leaf_write *w) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(w->dir, &in);
    if (m != NULL) {
        return m->ops->write_at(m->self, in, w->leaf, w->off, w->bytes, w->len);
    }
    const char *within = NULL;
    if (w->len != 0) {
        tell_the_cache_of_leaf(w); /* an empty write only makes the file: its contents stay */
    }
    struct xfs *vol = enter_path_keeping_names(w->dir, &within);
    int rc = vol == NULL ? KERR_NODEV : write_leaf_in(vol, within, w);
    leave_volume(vol);
    return rc;
}

int xfsmount_write_at(const char *dir, const char *leaf, uint64_t off, const void *bytes,
                      uint32_t len) {
    struct leaf_write w = {.dir = dir, .leaf = leaf, .off = off, .bytes = bytes, .len = len};
    return write_leaf(&w);
}

/* At offset 0, which is all `xfsmount_write_into` ever was (it had its own
 * copy of the sequence, with a creation time of 0). */
int xfsmount_write_into(const char *dir, const char *leaf, const void *bytes, uint32_t len) {
    struct leaf_write w = {.dir = dir, .leaf = leaf, .off = 0, .bytes = bytes, .len = len};
    return write_leaf(&w);
}

/* ── symbolic links ────────────────────────────────────────────────────── */

/* Splits a path into the directory holding it and the final component.
 *
 * Into a caller-provided buffer rather than returning a pointer, because the
 * directory part is a *prefix* of the path and there is nowhere to put the
 * terminator without writing into the caller's string. A path with no slash
 * belongs to the root of its volume, which is the case `"/"` covers.
 */
static int split_parent(const char *within, char *dir, uint32_t dirmax, const char **leaf) {
    uint32_t last = 0;
    uint32_t n = 0;
    bool found = false;
    for (n = 0; within[n] != '\0'; n++) {
        if (within[n] == '/') {
            last = n;
            found = true;
        }
    }
    if (!found || within[last + 1] == '\0') {
        return KERR_INVAL; /* no leaf to create */
    }
    if (last == 0) {
        dir[0] = '/';
        dir[1] = '\0';
    } else {
        if (last >= dirmax) {
            return KERR_NAMETOOLONG;
        }
        xfs_copy_bytes((uint8_t *)dir, (const uint8_t *)within, last);
        dir[last] = '\0';
    }
    *leaf = within + last + 1;
    return KERR_OK;
}

/* The link made on `vol`, entered. */
static int symlink_in(struct xfs *vol, const char *within, const char *target) {
    struct xfs_inode dir;
    char dirpath[256];
    const char *leaf = NULL;
    uint32_t namelen = 0;
    int rc = dir_and_leaf(vol, within, dirpath, sizeof dirpath, &leaf, &namelen);
    rc = rc != KERR_OK ? rc : xfs_path_lookup(vol, dirpath, &dir);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfs_symlink(vol, &dir, leaf, namelen, target, name_length(target), now_seconds(), NULL);
    return rc != KERR_OK ? rc : settle_later(vol); /* durable, as every other writer here */
}

int xfsmount_symlink(const char *path, const char *target) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return KERR_PERM; /* nor makes them */
    }
    const char *within = NULL;
    struct xfs *vol = enter_path(path, &within, EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : symlink_in(vol, within, target);
    leave_volume(vol);
    return rc;
}

/* What `readlink` answers for a path the names kept know is no link
 * (KERR_INVAL) or is not there; KERR_AGAIN when they do not say, or it is one. */
static int not_a_link_by_memory(const char *path) {
    const char *within = path;
    const struct xfs *vol = owner_of(path, &within);
    uint8_t kind = NAME_UNKNOWN;
    int rc = kept_kind(vol, within[0] == '\0' ? "/" : within, &kind);
    if (rc == KERR_OK) {
        return kind == NAME_LINK ? KERR_AGAIN : KERR_INVAL;
    }
    return rc;
}

int xfsmount_readlink(const char *path, char *out, uint32_t max, uint32_t *got) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->readlink != NULL ? m->ops->readlink(m->self, in, out, max, got)
                                        : KERR_INVAL; /* a filesystem with no links */
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = not_a_link_by_memory(path);
    if (rc != KERR_AGAIN) {
        return rc; /* a path's prefixes are asked this at every call that takes a path */
    }
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    /* **The check is the point of a separate call.** `readlink` on anything
     * that is not a link is `EINVAL`, and a caller that got the file's
     * contents instead would have no way to tell a symlink to "hello" from
     * a file containing the word. */
    *got = 0;
    rc = xfs_is_link(&ip) ? xfs_file_read(vol, &ip, 0, (uint8_t *)out, max, got) : KERR_INVAL;
    leave_volume(vol);
    return rc;
}

/* The existing file's inode number, on a frame of its own.
 *
 * `noinline` load-bearingly: a `struct xfs_inode` is large, and two of them
 * on one frame is 1136 bytes against the kernel's 1024-byte limit. Inlining
 * this would put them back together and the guard would refuse the build —
 * which is the guard working, and the fifth time this tree has answered it
 * the same way. */
static __attribute__((noinline)) int ino_of(struct xfs *vol, const char *within, uint64_t *ino) {
    struct xfs_inode ip;
    int rc = xfs_path_lookup(vol, within, &ip);
    if (rc == KERR_OK) {
        *ino = ip.ino;
    }
    return rc;
}

/* The volume both paths are on, and each path inside it. **A hard link or a
 * rename cannot cross a volume**: the name is an inode number, meaningless
 * outside the filesystem that issued it, and a rename is not a copy — EXDEV
 * is what the caller expects. */
static int one_volume(const char *from, const char *to, const char **fromwithin,
                      const char **towithin, struct xfs **vol) {
    struct xfs *a;
    struct xfs *b;
    *fromwithin = from;
    *towithin = to;
    a = owner_of(from, fromwithin);
    b = owner_of(to, towithin);
    if (a == NULL || b == NULL) {
        return KERR_NODEV;
    }
    *vol = a;
    return a == b ? KERR_OK : KERR_XDEV;
}

/* `op` on the volume both paths are on, entered exclusive; `names`: every kept name forgotten first. */
static int on_one_volume_for(const char *from, const char *to,
                             int (*op)(struct xfs *vol, const char *from, const char *to), bool names) {
    const char *fromwithin = NULL;
    const char *towithin = NULL;
    struct xfs *vol = NULL;
    int rc = one_volume(from, to, &fromwithin, &towithin, &vol);
    vol = rc == KERR_OK ? enter_volume_for(vol, EXCLUSIVE, names) : NULL;
    rc = rc != KERR_OK ? rc : (vol == NULL ? KERR_NODEV : op(vol, fromwithin, towithin));
    leave_volume(vol);
    return rc;
}

/* `op` on the volume both paths are on, entered exclusive, every kept name forgotten. */
static int on_one_volume(const char *from, const char *to,
                         int (*op)(struct xfs *vol, const char *from, const char *to)) {
    return on_one_volume_for(from, to, op, true);
}

/* The same for an `op` that forgets the names it changes itself (`rename_in`). */
static int on_one_volume_keeping_names(const char *from, const char *to,
                                       int (*op)(struct xfs *vol, const char *from, const char *to)) {
    return on_one_volume_for(from, to, op, false);
}

/* The second name made on `vol`, entered. */
static int link_in(struct xfs *vol, const char *fromwithin, const char *towithin) {
    uint64_t existing = 0;
    struct xfs_inode dir;
    char dirpath[256];
    const char *leaf = NULL;
    uint32_t namelen = 0;
    int rc = ino_of(vol, fromwithin, &existing);
    rc = rc != KERR_OK ? rc : dir_and_leaf(vol, towithin, dirpath, sizeof dirpath, &leaf, &namelen);
    rc = rc != KERR_OK ? rc : xfs_path_lookup(vol, dirpath, &dir);
    return rc != KERR_OK ? rc : xfs_link(vol, &dir, leaf, namelen, existing, now_seconds());
}

int xfsmount_link_path(const char *from, const char *to) {
    const char *fa = NULL, *fb = NULL;
    const struct vfs_mount *m = NULL;
    int frc = vfs_resolve_pair(from, to, &m, &fa, &fb);
    if (frc != KERR_NOENT) {
        return frc != KERR_OK ? frc : KERR_PERM; /* no hard links off the root */
    }
    return on_one_volume(from, to, link_in);
}

uint32_t xfsmount_symlink_limit(void) {
    const struct xfs *vol = xfsmount_fs();
    return vol == NULL ? 0 : xfs_symlink_max(vol);
}

/* Moves a name, which is what log rotation is made of.
 *
 * `xfs_rename` has been here since the write path was tested on the board;
 * like hard links it was simply never exposed to a program. Rotation needs
 * exactly this and nothing else: there is no `ftruncate` either, so moving
 * the file aside is the only mechanism a log can use to stay bounded.
 *
 * Two directory inodes are live at once here, which the frame guard would
 * refuse at 1136 bytes, so each lookup stands on its own frame through
 * `ino_of`-style helpers. The source directory is resolved to an inode
 * because `xfs_rename` needs it; the destination's likewise.
 */
static __attribute__((noinline)) int dir_and_leaf(struct xfs *vol, const char *within, char *dir,
                                                  uint32_t dirmax, const char **leaf,
                                                  uint32_t *namelen) {
    int rc = split_parent(within, dir, dirmax, leaf);
    if (rc != KERR_OK) {
        return rc;
    }
    *namelen = 0;
    while ((*leaf)[*namelen] != '\0') {
        (*namelen)++;
    }
    (void)vol;
    return KERR_OK;
}

/* The two directory inodes, on a frame of their own for the frame guard's
 * sake — two of them plus the caller's buffers is past the kernel's 1024
 * bytes, and `noinline` is what keeps them from being summed back together. */
static __attribute__((noinline)) int rename_resolved(struct xfs *vol, const char *fromdir,
                                                     const char *fromleaf, uint32_t fromlen,
                                                     const char *todir, const char *toleaf,
                                                     uint32_t tolen) {
    struct xfs_inode olddir;
    struct xfs_inode newdir;
    int rc = look_up_held(vol, fromdir, &olddir);
    uint32_t i = 0;
    if (rc != KERR_OK) {
        return rc;
    }
    while (fromdir[i] != '\0' && fromdir[i] == todir[i]) {
        i++;
    }
    if (fromdir[i] == todir[i]) {
        newdir = olddir; /* within one directory: it was just looked up */
    } else {
        rc = look_up_held(vol, todir, &newdir);
    }
    if (rc != KERR_OK) {
        return rc;
    }
    return xfs_rename(vol, &olddir, fromleaf, fromlen, &newdir, toleaf, tolen, now_seconds());
}

/* Whether a rename takes a directory from its place or puts something where one is: then every kept name
 * that has the directory in its path is stale, and all are forgotten. A file renamed to a name no directory
 * has changes two names (2027-01-01: every rename forgot them all, and the open after it walked each
 * directory of its path on the disk again, 467 us). Anything but two plain answers counts as a directory. */
static bool a_directory_moves(struct xfs *vol, const char *fromwithin, const char *towithin, uint64_t *moved) {
    struct xfs_inode ip;
    int rc = look_up_held(vol, fromwithin, &ip);
    *moved = rc == KERR_OK ? ip.ino : 0u;
    if (rc != KERR_OK || (ip.mode & 0170000u) == 0040000u) {
        return true;
    }
    rc = look_up_held(vol, towithin, &ip);
    return rc != KERR_NOENT && (rc != KERR_OK || (ip.mode & 0170000u) == 0040000u);
}

/* The rename on `vol`, entered: the kept names it changes forgotten here (`on_one_volume_keeping_names`). */
static int rename_in(struct xfs *vol, const char *fromwithin, const char *towithin) {
    char fromdir[256];
    char todir[256];
    const char *fromleaf = NULL;
    const char *toleaf = NULL;
    uint32_t fromlen = 0;
    uint32_t tolen = 0;
    uint64_t moved = 0;
    int rc = dir_and_leaf(vol, fromwithin, fromdir, sizeof fromdir, &fromleaf, &fromlen);
    rc = rc != KERR_OK ? rc : dir_and_leaf(vol, towithin, todir, sizeof todir, &toleaf, &tolen);
    if (rc != KERR_OK || a_directory_moves(vol, fromwithin, towithin, &moved)) {
        xfsmount_forget_names(); /* names under a directory that moves or goes are all stale */
        return rc != KERR_OK ? rc : rename_resolved(vol, fromdir, fromleaf, fromlen, todir, toleaf, tolen);
    }
    forget_the_name(vol, fromdir, fromleaf), forget_the_name(vol, todir, toleaf);
    rc = rename_resolved(vol, fromdir, fromleaf, fromlen, todir, toleaf, tolen);
    if (rc == KERR_OK) {
        keep_the_name_now(vol, fromdir, fromleaf, 0); /* the old name is gone, the new one is the file's */
        keep_the_name_now(vol, todir, toleaf, moved);
    } else {
        forget_the_name(vol, fromdir, fromleaf), forget_the_name(vol, todir, toleaf);
    }
    return rc;
}

/* The rename on `vol`, entered, to a name nothing has. */
static int rename_new_in(struct xfs *vol, const char *fromwithin, const char *towithin) {
    uint64_t ino = 0;
    int rc = ino_at(vol, towithin, &ino);
    if (rc == KERR_NOENT) {
        return rename_in(vol, fromwithin, towithin);
    }
    return rc == KERR_OK ? KERR_EXIST : rc;
}

int xfsmount_rename_new(const char *from, const char *to) {
    const char *fa = NULL, *fb = NULL;
    const struct vfs_mount *m = NULL;
    int frc = vfs_resolve_pair(from, to, &m, &fa, &fb);
    if (frc != KERR_NOENT) {
        return frc != KERR_OK ? frc : KERR_INVAL;
    }
    about_to_change(to);
    return on_one_volume_keeping_names(from, to, rename_new_in);
}

int xfsmount_rename_path(const char *from, const char *to) {
    const char *fa = NULL, *fb = NULL;
    const struct vfs_mount *m = NULL;
    int frc = vfs_resolve_pair(from, to, &m, &fa, &fb);
    if (frc != KERR_NOENT) {
        return frc != KERR_OK ? frc : m->ops->rename(m->self, fa, fb);
    }
    tell_the_cache(to, true);
    about_to_change(to); /* the file this name had is replaced; `from`'s keeps its inode */
    return on_one_volume_keeping_names(from, to, rename_in);
}

/* ── mode and owner ───────────────────────────────────────────────────────
 *
 * Each enters the path's volume and looks the path up through
 * `enter_and_look_up`, which is shared rather than copied because a second
 * copy of "find the volume, look the path up, call through" is where the
 * volume check — and now the lock — gets dropped.
 */

int xfsmount_chmod_path(const char *path, uint32_t mode) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->chmod != NULL ? m->ops->chmod(m->self, in, mode & 07777u) : KERR_PERM;
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_and_look_up(path, EXCLUSIVE, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_chmod(vol, &ip, mode, now_seconds());
    rc = rc != KERR_OK ? rc : settle_later(vol);
    leave_volume(vol);
    return rc;
}

int xfsmount_chown_path(const char *path, uint32_t uid, uint32_t gid) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return KERR_PERM;
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_and_look_up(path, EXCLUSIVE, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_chown(vol, &ip, uid, gid, now_seconds());
    rc = rc != KERR_OK ? rc : settle_later(vol);
    leave_volume(vol);
    return rc;
}

int xfsmount_owner_of(const char *path, uint32_t *uid, uint32_t *gid) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->owner(m->self, in, uid, gid);
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_and_look_up(path, SHARED, &vol, &ip);
    if (rc != KERR_OK) {
        return rc;
    }
    leave_volume(vol);
    *uid = ip.uid;
    *gid = ip.gid;
    return KERR_OK;
}

int xfsmount_sync_mounted(void) {
    return volumes_flush_fat_owed();
}

int xfsmount_sync_path(const char *path) {
    const char *in = NULL;
    return vfs_resolve(path, &in) != NULL ? volumes_flush_fat_owed() : xfsmount_flush();
}

int xfsmount_flush(void) {
    const char *within = NULL;
    int cache_rc = cache_hooks != NULL ? cache_hooks->flush_all() : KERR_OK; /* what programs wrote, first */
    int behind_rc = xfsmount_checkpoint();                                    /* other volumes it went to */
    int fat_rc = volumes_flush_fat();
    struct xfs *vol = enter_path("/", &within, EXCLUSIVE);
    int rc = vol == NULL ? KERR_NODEV : fat_rc;
    /* **The whole cache, not one file's blocks.** A per-file flush would
     * need to know which buffers belong to which inode, which this cache
     * does not record — and a sync that silently missed the inode while
     * writing the data back is worse than one that writes more than it had
     * to. Flushing everything is slower and correct. */
    rc = rc != KERR_OK ? rc : xfs_flush(vol); /* a checkpoint: the log is marked clean */
    leave_volume(vol);
    rc = rc != KERR_OK ? rc : cache_rc;
    return rc != KERR_OK ? rc : behind_rc;
}

/* A byte range in whole blocks: the start rounded down, the end too (a
 * partial block at the end is not wholly in the range), and the minimum
 * rounded up — at least one block. An end past the top of the address space
 * means "to the end". */
static struct xfs_trim_range trim_blocks(const struct xfs *vol, uint64_t start, uint64_t len,
                                         uint64_t minlen) {
    uint64_t end = len > UINT64_MAX - start ? UINT64_MAX : start + len;
    uint64_t first = start >> vol->blocklog, last = end >> vol->blocklog;
    uint64_t min = (minlen + vol->blocksize - 1u) >> vol->blocklog;
    return (struct xfs_trim_range){.start = first, .len = last > first ? last - first : 0,
                                   .minlen = min > 0 ? min : 1u};
}

/* Exclusive: a trim flushes first and reads the free-space trees a writer
 * changes. */
int xfsmount_trim(const char *path, uint64_t start, uint64_t len, uint64_t minlen,
                  uint64_t *trimmed) {
    const char *in = NULL, *within = NULL;
    struct xfs *vol;
    struct xfs_trim_range r;
    uint64_t blocks = 0;
    int rc;
    *trimmed = 0;
    if (vfs_resolve(path, &in) != NULL) {
        return KERR_NOTSUP;
    }
    vol = enter_path(path, &within, EXCLUSIVE);
    if (vol == NULL) {
        return KERR_NODEV;
    }
    r = trim_blocks(vol, start, len, minlen);
    rc = r.len == 0 ? KERR_INVAL : xfs_trim(vol, &r, &blocks);
    *trimmed = blocks << vol->blocklog;
    leave_volume(vol);
    return rc;
}

int xfsmount_counters(const char *path, struct xfs_counters *out) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->counters != NULL ? m->ops->counters(m->self, out) : KERR_NOTSUP;
    }
    const char *within = NULL;
    struct xfs *vol = enter_path(path, &within, SHARED);
    int rc = vol == NULL ? KERR_NODEV : xfs_counters(vol, out);
    leave_volume(vol);
    return rc;
}

int xfsmount_times(const char *path, uint64_t *atime_s, uint64_t *mtime_s, uint64_t *ctime_s) {
    const char *in = NULL;
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    *atime_s = 0;
    *mtime_s = 0;
    *ctime_s = 0;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->times != NULL ? m->ops->times(m->self, in, atime_s, mtime_s, ctime_s)
                                     : KERR_NOTSUP;
    }
    rc = enter_and_look_up(path, SHARED, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_times(vol, &ip, atime_s, mtime_s, ctime_s);
    leave_volume(vol);
    return rc;
}

int xfsmount_utimes_path(const char *path, uint64_t atime_s, uint64_t mtime_s) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        uint32_t mode = 0, nlink = 0;
        uint64_t size = 0;
        return m->ops->stat_full(m->self, in, &mode, &size, &nlink); /* one time, kept by the server */
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc = enter_and_look_up(path, EXCLUSIVE, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_utimes(vol, &ip, atime_s, mtime_s, now_seconds());
    rc = rc != KERR_OK ? rc : settle_later(vol);
    leave_volume(vol);
    return rc;
}

int xfsmount_truncate_path(const char *path, uint64_t size) {
    const char *in = NULL;
    const struct vfs_mount *m = vfs_resolve(path, &in);
    if (m != NULL) {
        return m->ops->truncate(m->self, in, size);
    }
    struct xfs *vol = NULL;
    struct xfs_inode ip;
    int rc;
    about_to_change(path);
    tell_the_cache(path, false);
    rc = enter_and_look_up(path, EXCLUSIVE, &vol, &ip);
    rc = rc != KERR_OK ? rc : xfs_truncate(vol, &ip, size, now_seconds());
    leave_volume(vol);
    return rc;
}

/* ── the live check (ROADMAP §3 L2) ────────────────────────────────────── */

/* The XFS volume `path` is on, for a check or repair that takes the lock
 * itself; KERR_NOTSUP for a path on another filesystem, KERR_NODEV none. */
static int volume_to_examine(const char *path, struct xfs **vol) {
    const char *in = NULL;
    const char *within = path;
    if (vfs_resolve(path, &in) != NULL) {
        return KERR_NOTSUP; /* not this kernel's XFS: FAT, netfs, an overlay */
    }
    *vol = owner_of(path, &within);
    return *vol == NULL ? KERR_NODEV : KERR_OK;
}

int xfsmount_check(const char *path, struct xfs_repair_report *r) {
    struct xfs *vol = NULL;
    int rc = volume_to_examine(path, &vol);
    *r = (struct xfs_repair_report){0};
    /* The check takes the lock itself (shared, xfs_check_live). */
    return rc != KERR_OK ? rc : xfsboot_check_live(vol, path, r);
}

int xfsmount_repair(const char *path, struct xfs_repair_report *r) {
    struct xfs *vol = NULL;
    int rc = volume_to_examine(path, &vol);
    *r = (struct xfs_repair_report){0};
    if (rc != KERR_OK) {
        return rc;
    }
    /* The repair takes the lock itself (shared, xfs_repair_live), and moves
     * names under it: none is kept while it runs, nor from before it. */
    names_paused++;
    xfsmount_forget_names();
    rc = xfsboot_repair_live(vol, path, r);
    xfsmount_forget_names();
    names_paused--;
    return rc;
}
