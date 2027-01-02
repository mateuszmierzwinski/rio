#include "kernel/klock.h"
#include "kernel/filecache.h"
#include "kernel/chardev.h"
#include "kernel/fdobjects.h"

#include "kernel/kcost.h"
#include "kernel/pollwait.h"
#include "kernel/filepages.h"

#include "core/reclock.h"
#include "kernel/random.h"
#include "kernel/perm.h"

#include "core/klog.h"
#include "kernel/net.h"
#include "kernel/procfs.h"
#include "kernel/pty.h"

#include <stddef.h>

#include "core/console.h"
#include "core/bytes.h"
#include "core/errno.h"
#include "core/access.h"
#include "core/caps.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/tty.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"

/* ── the console ────────────────────────────────────────────────────────── */

/* Reading the console is reading the **terminal** now: a line at a time,
 * blocking until one is typed, and refused with `SIGTTIN` for a process
 * that is not in the foreground group.
 *
 * It used to return 0 — end of file — because nothing was wired to the
 * input side, and the comment said so. That answer was true and is now
 * wrong, which is the usual fate of a stub that reports success. */
static int32_t console_file_read(struct file *f, void *buf, uint32_t n) {
    (void)f;
    return ktty_read(buf, n);
}

/* Ready when a line is waiting, so `poll` on the console means something.
 * `NULL` meant "always ready both ways", which for the read side was a lie
 * that a runtime acts on by reading and getting nothing. */
static uint32_t console_file_poll(struct file *f) {
    (void)f;
    /* Writable always; readable when a line is waiting. `NULL` here meant
     * "always ready for everything", which for the read side was a lie a
     * runtime acts on by reading and getting nothing. */
    return EPOLLOUT | (ktty_ready() ? EPOLLIN : 0u);
}


/* `TCSETS*`: the whole mode, adopted or refused (`EINVAL`) as one — a flag
 * the terminal would ignore is never reported as set. */
static int32_t set_terminal(virt_t arg) {
    struct ktty_mode m;
    int32_t rc = ktty_copy_mode_in(arg, &m);
    return rc != 0 ? rc : ktty_set_mode(&m);
}

/* The terminal's attribute requests, and how much is waiting to be read. */
static int32_t console_attr_ioctl(uint32_t request, virt_t arg) {
    struct ktty_mode m;
    uint32_t pending;
    switch (request) {
    case TCGETS:
        ktty_get_mode(&m);
        return ktty_copy_mode_out(arg, &m);
    case TCSETS:
    case TCSETSW:
    case TCSETSF:
        return set_terminal(arg);
    case FIONREAD_REQ:
        pending = ktty_pending();
        return uspace_copy_out(arg, &pending, sizeof pending) == KERR_OK ? 0 : KERR_FAULT;
    default:
        return KERR_NOTTY;
    }
}

/* `ioctl`, for the two things a program asks a terminal.
 *
 * A program that cannot get a window size lays itself out for 0x0, and one
 * that cannot find the foreground group cannot do job control at all. The
 * rest of `ioctl` is refused rather than pretended: returning 0 for an
 * unknown request tells a caller its request was honoured. */
static int32_t console_file_ioctl(struct file *f, uint32_t request, virt_t arg) {
    struct user_winsize ws;
    uint32_t pgid;
    (void)f;
    switch (request) {
    case TIOCGWINSZ:
        ktty_window(&ws.rows, &ws.cols);
        ws.xpixel = 0;
        ws.ypixel = 0;
        return uspace_copy_out(arg, &ws, sizeof ws) == KERR_OK ? 0 : KERR_FAULT;
    case TIOCSWINSZ:
        if (uspace_copy_in(&ws, arg, sizeof ws) != KERR_OK) {
            return KERR_FAULT;
        }
        ktty_set_window(ws.rows, ws.cols);
        return 0;
    case TIOCGPGRP:
        pgid = ktty_foreground();
        return uspace_copy_out(arg, &pgid, sizeof pgid) == KERR_OK ? 0 : KERR_FAULT;
    case TIOCSPGRP:
        if (uspace_copy_in(&pgid, arg, sizeof pgid) != KERR_OK) {
            return KERR_FAULT;
        }
        ktty_set_foreground(pgid);
        return 0;
    default:
        return console_attr_ioctl(request, arg);
    }
}

/* Named for the object rather than the operation, because `console_write`
 * is already the console port's own function and this is the file layer's
 * adapter onto it. */
static int32_t console_file_write(struct file *f, const void *buf, uint32_t n) {
    (void)f;
    ktty_write(buf, n);
    return (int32_t)n;
}

static const struct file_ops console_ops = {
    .kind = "/dev/console",
    .read = console_file_read,
    .write = console_file_write,
    .poll = console_file_poll,
    .ioctl = console_file_ioctl,
};

int fdobjects_open_console(void) {
    for (uint32_t i = 0; i < 3u; i++) {
        struct file *f = file_new(&console_ops, NULL, 0);
        int fd = fd_install(f);
        if (fd < 0) {
            return fd;
        }
    }
    return KERR_OK;
}

/* ── the eventfd ────────────────────────────────────────────────────────── */

/* A counter, and the semantics are the counter: a write adds, a read takes
 * it all and leaves zero, and a read of zero is a would-block rather than
 * end of file — a reader that got 0 bytes would take it for end of file and
 * stop polling. */
struct eventfd {
    uint64_t count;
};

static int32_t eventfd_read(struct file *f, void *buf, uint32_t n) {
    struct eventfd *e = f->priv;
    if (n < 8u) {
        return KERR_INVAL;
    }
    if (e->count == 0) {
        return KERR_AGAIN;
    }
    *(uint64_t *)buf = e->count;
    e->count = 0;
    file_readiness_changed(f);
    return 8;
}

static int32_t eventfd_write(struct file *f, const void *buf, uint32_t n) {
    struct eventfd *e = f->priv;
    if (n != 8u) {
        return KERR_INVAL;
    }
    e->count += *(const uint64_t *)buf;
    /* **The point of the whole object**: waking whoever is waiting. A
     * runtime writes here to interrupt its own poller, and a kernel that
     * only stores the number leaves the poller asleep until its original
     * timeout — which turned a 50 ms sleep into 950 ms. */
    file_readiness_changed(f);
    (void)sched_futex_wake(SCHED_POLLER_KEY, 64u);
    return 8;
}

static uint32_t eventfd_poll(struct file *f) {
    const struct eventfd *e = f->priv;
    return EPOLLOUT | (e->count != 0 ? EPOLLIN : 0u);
}

static void eventfd_release(struct file *f) {
    kfree(f->priv);
}

static const struct file_ops eventfd_ops = {
    .kind = "anon_inode:[eventfd]",
    .read = eventfd_read,
    .write = eventfd_write,
    .poll = eventfd_poll,
    .release = eventfd_release,
};

int fdobjects_open_eventfd(uint64_t initial, uint32_t flags) {
    struct eventfd *e = kzalloc(sizeof *e);
    struct file *f;
    if (e == NULL) {
        return KERR_NOMEM;
    }
    e->count = initial;
    f = file_new(&eventfd_ops, e, flags);
    if (f == NULL) {
        kfree(e);
        return KERR_NOMEM;
    }
    return fd_install(f);
}

/* ── the few paths that exist ───────────────────────────────────────────── */

/* `/dev/virtual/kernel_logger`: the log's last lines, as a file.
 *
 * **A snapshot taken at open, not a stream.** The log keeps moving, and a
 * reader that got whatever happened to be in the ring between its two
 * `read` calls would see a line twice or not at all. Taking the tail once
 * means two reads of one descriptor return one consistent document, which
 * is what a program expects of a file.
 *
 * Read-only: a write would be a program claiming the kernel said something.
 */
#define KLOG_SNAPSHOT_BYTES (KLOG_TAIL_LINES * (KLOG_LINE_MAX + 1u))

/* **One snapshot per descriptor**, taken at open and freed at close. They
 * were one global each (the log, /proc, resolv.conf) on the reasoning that
 * only one open happens at a time — but descriptors outlive the open, so a
 * process holding a /proc descriptor read whatever the next opener's file
 * said, root's included, and two readers moved each other's offset. */
struct snapshot {
    uint32_t len;
    uint32_t offset;
    char text[];
};

static int32_t snapshot_read(struct file *f, void *buf, uint32_t n) {
    struct snapshot *s = f->priv;
    uint32_t left, take;
    if (s == NULL || s->offset >= s->len) {
        return 0; /* the end of the snapshot, as a file ends */
    }
    left = s->len - s->offset;
    take = n < left ? n : left;
    for (uint32_t i = 0; i < take; i++) {
        ((uint8_t *)buf)[i] = (uint8_t)s->text[s->offset + i];
    }
    s->offset += take;
    return (int32_t)take;
}

static void snapshot_release(struct file *f) {
    kfree(f->priv);
    f->priv = NULL;
}

static int32_t klog_write_refused(struct file *f, const void *buf, uint32_t n) {
    (void)f;
    (void)buf;
    (void)n;
    /* Not `EBADF`, which would say the descriptor is wrong. The descriptor
     * is fine; the file is the kernel's account of itself. */
    return KERR_PERM;
}

static const struct file_ops klog_ops = {
    .read = snapshot_read,
    .release = snapshot_release,
    .write = klog_write_refused,
};

/* `/etc/resolv.conf`, synthesised from what DHCP learned.
 *
 * **The kernel has no resolver and should not have one** — resolving a name
 * means a UDP exchange, a cache and a policy, none of which belong in here.
 * What the kernel does have is the only copy of the resolver's address: it
 * arrived in a DHCP option and was stored on the interface, where nothing in
 * user space could reach it. So a program could not resolve a name, not for
 * want of a resolver but for want of the one line that says where to ask.
 *
 * This is that line, in the file every resolver already looks in — so a
 * stock Go binary's `net.LookupHost` works with nothing ported.
 *
 * **A real file wins.** The filesystem is tried first and this is the
 * fallback, because an operator who wrote their own `/etc/resolv.conf` meant
 * it, and a kernel that shadowed it would be overriding a decision it cannot
 * see. Synthesising only when the file is absent is also what makes this
 * safe on a read-only root. */
#define RESOLV_SNAPSHOT_BYTES 64u

/* "nameserver a.b.c.d\n", built without a formatter: this runs under the
 * kernel lock on the open path and `ip4_format` is already here. */
static void fill_resolv_snapshot(struct snapshot *snap) {
    char ip[16];
    const char *prefix = "nameserver ";
    struct netif *nif = knet_interface();
    uint32_t at = 0;
    if (nif == NULL || knet_resolver() == 0) {
        return; /* nothing learned: an empty file, which is a true answer */
    }
    while (prefix[at] != '\0') {
        snap->text[at] = prefix[at];
        at++;
    }
    (void)ip4_format(knet_resolver(), ip);
    for (uint32_t i = 0; ip[i] != '\0' && at < RESOLV_SNAPSHOT_BYTES - 2u; i++) {
        snap->text[at++] = ip[i];
    }
    snap->text[at++] = '\n';
    snap->len = at;
}


static const struct file_ops procfile_ops = {
    .read = snapshot_read,
    .release = snapshot_release,
    .write = klog_write_refused,
};

/* Writing a thread's name, as `pthread_setname_np` does for another thread:
 * at most 15 bytes of it, a newline at the end dropped. Only for a thread of
 * the caller's own process (EINVAL, as Linux). */
static int32_t comm_write(struct file *f, const void *buf, uint32_t n) {
    struct task_path t = procfs_task(f->path != NULL ? f->path : "");
    const struct uproc *me = uspace_current();
    uint64_t tid = t.tid != 0 ? t.tid : t.pid != 0 ? t.pid : me->pid;
    char name[THREAD_NAME_BYTES] = {0};
    uint32_t take = n < sizeof name ? n : (uint32_t)sizeof name - 1u;
    if (t.part != TASK_COMM || sched_proc_of(tid) != me) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(name, (virt_t)(uintptr_t)buf, take) != KERR_OK) {
        return KERR_FAULT;
    }
    if (take > 0 && name[take - 1u] == '\n') {
        name[take - 1u] = '\0';
    }
    return sched_set_name_of(tid, name) ? (int32_t)n : KERR_SRCH;
}

static const struct file_ops comm_ops = {
    .read = snapshot_read,
    .release = snapshot_release,
    .write = comm_write,
};

/* The calling process's pid, 0 for a kernel thread: whose /proc/<pid> files
 * it may write. */
static uint32_t my_pid(void) {
    const struct uproc *me = uspace_current();
    return me != NULL ? me->pid : 0u;
}

/* A write to a writable procfs file (`procfs_add_writer`): copied in whole
 * or refused, then given to the file's writer. */
static int32_t proc_write(struct file *f, const void *buf, uint32_t n) {
    char text[PROCFS_WRITE_MAX + 1u] = {0};
    procfs_write_fn fn = procfs_writer_for(f->path != NULL ? f->path : "", my_pid());
    if (fn == NULL) {
        return KERR_PERM;
    }
    if (n > PROCFS_WRITE_MAX) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(text, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return KERR_FAULT;
    }
    return fn(text, n);
}

static const struct file_ops proc_write_ops = {
    .read = snapshot_read,
    .release = snapshot_release,
    .write = proc_write,
};

static const struct file_ops resolv_ops = {
    .read = snapshot_read,
    .release = snapshot_release,
    .write = klog_write_refused,
};

/* `/dev/null`: reads end immediately, writes vanish. */
static int32_t null_read(struct file *f, void *buf, uint32_t n) {
    (void)f;
    (void)buf;
    (void)n;
    return 0;
}

static int32_t null_write(struct file *f, const void *buf, uint32_t n) {
    (void)f;
    (void)buf;
    return (int32_t)n;
}

/* `/dev/zero`: reads give zeros, for ever. */
static int32_t zero_read(struct file *f, void *buf, uint32_t n) {
    uint8_t *to = buf;
    (void)f;
    for (uint32_t i = 0; i < n; i++) {
        to[i] = 0;
    }
    return (int32_t)n;
}

/* `/dev/urandom` and `/dev/random`: the kernel's generator, which never
 * blocks once seeded (as `getrandom` already behaves). A write is accepted
 * and ignored, as Linux accepts one without crediting entropy. */
static int32_t random_read(struct file *f, void *buf, uint32_t n) {
    (void)f;
    random_fill(buf, n);
    return (int32_t)n;
}

static const struct file_ops null_ops = {.read = null_read, .write = null_write};
static const struct file_ops zero_ops = {.read = zero_read, .write = null_write};
static const struct file_ops random_ops = {.read = random_read, .write = null_write};

/* ── a regular file ─────────────────────────────────────────────────────── */

/* A file off the disk, opened for reading: **its path, read where it is
 * asked for**, and its bytes held whole only once something maps it.
 *
 * It used to read the whole file into the kernel's heap at open, because
 * `xfsmount` once read files only by name. It reads by offset now
 * (`xfsmount_read_path_at`, what a read-write descriptor has used for
 * SQLite), so a reader costs nothing until it reads, a file of any size
 * opens, and a file server sending fifty photos at once does not hold fifty
 * photos in kernel memory. A **mapping** still wants the file's bytes in
 * memory (the fault path cannot sleep on a disk), so `mmap` loads them
 * once, up to WHOLE_FILE_MAX_BYTES, and reads then come from that copy, so a
 * mapping and a read agree.
 *
 * Reads are live, as Linux's are: a file another descriptor writes is read
 * as it is now, and its end is its size now. */
#define DISKFILE_PATH_MAX 256u

struct diskfile {
    const uint8_t *bytes; /* NULL until a mapping asks; then the whole file, the cache's (kernel/filecache.h) */
    uint32_t mapped_size;
    bool frames;     /* bytes are the cache's page frames: a mapping may map them as they are */
    uint64_t offset; /* how much of it this descriptor has handed over */
    uint64_t identity; /* reclock_identity of the path, fstat's inode */
    char path[DISKFILE_PATH_MAX];
    bool orphan;     /* unlinked while open: removed at the last close */
    bool used;       /* claimed before anything that can sleep */
    struct pagecache_file *pages; /* what reads go through (kernel/filepages.h); NULL: by path */
    bool pages_asked;             /* asked for at the first read, once */
};

static struct diskfile diskfiles[FILES_MAX];
static uint32_t writefiles_end, diskfiles_end; /* with `writers_of`, below */

static int32_t read_path_bounced(const char *path, void *buf, uint32_t n, uint64_t at);
static uint32_t writers_of(const char *path);
static const char *readable_writer_path(const struct file *f, bool *is_writer);
static void copy_path(const char *from, char *to, uint32_t room);

/* A free slot, **claimed at once**: the open that fills it can sleep
 * (NVMe, netfs), and two opens must not take one slot. */
static struct diskfile *diskfile_alloc(void) {
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (!diskfiles[i].used) {
            diskfiles[i] = (struct diskfile){.used = true};
            diskfiles_end = i + 1u > diskfiles_end ? i + 1u : diskfiles_end;
            return &diskfiles[i];
        }
    }
    return NULL;
}

/* The file's pages in the cache, asked for at the first read: a descriptor
 * that is only mapped or run never needs them. NULL for a file that is not
 * on this kernel's XFS. */
static struct pagecache_file *diskfile_pages(struct diskfile *d) {
    if (!d->pages_asked) {
        d->pages_asked = true; /* before the look-up, which may sleep */
        (void)filepages_open(d->path, &d->pages);
    }
    return d->pages;
}

/* n bytes at `off` into the caller's buffer: from the mapped copy when
 * there is one, otherwise from the file's pages. */
static int32_t diskfile_read_at(const struct diskfile *d, void *buf, uint32_t n, uint64_t off) {
    uint32_t take;
    if (d->bytes == NULL) {
        struct pagecache_file *pages = KCOST(KCOST_PREAD_PAGES, diskfile_pages((struct diskfile *)d));
        return pages != NULL ? filepages_read(pages, buf, n, off) : read_path_bounced(d->path, buf, n, off);
    }
    take = off >= d->mapped_size ? 0u
                                 : (d->mapped_size - off < n ? (uint32_t)(d->mapped_size - off) : n);
    if (take == 0) {
        return 0;
    }
    return uspace_copy_out((virt_t)(uintptr_t)buf, d->bytes + off, take) == KERR_OK
               ? (int32_t)take
               : KERR_FAULT;
}

static int32_t diskfile_read(struct file *f, void *buf, uint32_t n) {
    struct diskfile *d = f->priv;
    int32_t got = diskfile_read_at(d, buf, n, d->offset);
    d->offset += got > 0 ? (uint64_t)got : 0u;
    return got;
}

static int32_t diskfile_pread(struct file *f, void *buf, uint32_t n, uint64_t off) {
    return diskfile_read_at(f->priv, buf, n, off);
}

/* The file's size as it is now (the mapped copy's, once mapped). */
static uint64_t diskfile_size(const struct diskfile *d) {
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    if (d->bytes != NULL) {
        return d->mapped_size;
    }
    return xfsmount_stat_full(d->path, &mode, &size, &nlink) == KERR_OK ? size : 0u;
}

static void diskfile_release(struct file *f) {
    struct diskfile *d = f->priv;
    bool remove = d->orphan;
    char path[DISKFILE_PATH_MAX];
    struct pagecache_file *pages = d->pages;
    copy_path(d->path, path, sizeof path);
    filecache_done(d->bytes); /* the cache keeps them for the next who maps the file */
    *d = (struct diskfile){0};
    filepages_close(pages);
    if (remove && writers_of(path) == 0) {
        (void)xfsmount_unlink_path(path); /* the last close of a removed file */
    }
}

/* `FIONREAD` on a file: what is left after this descriptor's offset. */
static int32_t diskfile_ioctl(struct file *f, uint32_t request, virt_t arg) {
    const struct diskfile *d = f->priv;
    uint64_t size;
    uint32_t left;
    if (request != FIONREAD_REQ || d == NULL) {
        return KERR_NOTTY;
    }
    size = diskfile_size(d);
    left = size <= d->offset ? 0u : (size - d->offset > 0x7fffffffu ? 0x7fffffffu
                                                                     : (uint32_t)(size - d->offset));
    return uspace_copy_out(arg, &left, sizeof left) == KERR_OK ? 0 : KERR_FAULT;
}

static const struct file_ops diskfile_ops = {.read = diskfile_read, .ioctl = diskfile_ioctl,
                                             .release = diskfile_release,
                                             .pread = diskfile_pread};

/* The whole file in memory for a mapping, once: the cache's copy, shared
 * with every other descriptor that maps the file. */
static int diskfile_load(struct diskfile *d) {
    const uint8_t *bytes = NULL;
    uint32_t size = 0;
    int rc;
    if (d->bytes != NULL) {
        return KERR_OK;
    }
    filepages_flush_path(d->path); /* what programs wrote and the filesystem lacks */
    rc = filecache_read_file(d->path, WHOLE_FILE_MAX_BYTES, &bytes, &size);
    if (rc == KERR_OK && d->bytes != NULL) {
        filecache_done(bytes); /* another thread of the process mapped it while this one slept */
        return KERR_OK;
    }
    if (rc != KERR_OK) {
        return rc;
    }
    d->bytes = bytes;
    d->mapped_size = size;
    d->frames = filecache_frames(bytes);
    return KERR_OK;
}

/* The same question asked of the object rather than a descriptor, which is
 * what a *mapping* has: it holds the file itself, precisely so that it does
 * not depend on a descriptor number that the program may have closed. The
 * fault path asks this and cannot sleep, so it never loads: `mmap` did. */
int fdobjects_file_of_object(void *object, const uint8_t **bytes, uint32_t *size, bool *frames) {
    const struct file *f = object;
    const struct diskfile *d;
    if (f == NULL || f->ops != &diskfile_ops) {
        return KERR_NODEV;
    }
    d = f->priv;
    if (d->bytes == NULL) {
        return KERR_NODEV;
    }
    *bytes = d->bytes;
    *size = d->mapped_size;
    *frames = d->frames;
    return KERR_OK;
}

/* A loaded object of the file at path, for a mapping alone. */
static int mapped_copy_of(const char *path, struct file **out) {
    struct diskfile *d = diskfile_alloc();
    int rc;
    if (d == NULL) {
        return KERR_NOMEM;
    }
    copy_path(path, d->path, sizeof d->path);
    d->identity = reclock_identity(path);
    rc = diskfile_load(d);
    *out = rc == KERR_OK ? file_new(&diskfile_ops, d, O_RDONLY) : NULL;
    if (*out == NULL) {
        filecache_done(d->bytes);
        *d = (struct diskfile){0};
        return rc != KERR_OK ? rc : KERR_NOMEM;
    }
    return KERR_OK;
}

int fdobjects_mapped_file(int32_t fd, struct file **out) {
    struct file *f = fd_use(fd);
    bool is_writer = false;
    const char *path;
    int rc;
    if (f == NULL) {
        return KERR_BADF;
    }
    path = readable_writer_path(f, &is_writer);
    if (is_writer) {
        return path == NULL ? KERR_ACCES : mapped_copy_of(path, out);
    }
    if (f->ops != &diskfile_ops) {
        return KERR_NODEV;
    }
    rc = diskfile_load(f->priv);
    *out = rc == KERR_OK ? file_get(f) : NULL;
    return rc;
}

static int open_directory(const char *path);
static int open_for_writing(const char *path, uint32_t flags, uint32_t mode);

/* **A directory is a different kind of descriptor.** It used to fall through
 * to the file path and be refused as unreadable, so `os.ReadDir` failed at the
 * open and never reached `getdents64`. */
static bool is_directory(const char *path) {
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    return xfsmount_stat_full(path, &mode, &size, &nlink) == KERR_OK &&
           (mode & 0170000u) == 0040000u;
}

/* A regular file opened to read, if the caller may: **the permission rule's
 * first caller.** `access_permitted` and `uspace_may_access` were written with
 * §1's identity model and nothing asked them anything; opening a file by name
 * is where the owner/group/other bits mean something, and the mode comes from
 * the filesystem's own inode rather than from a guess. */
int fdobjects_open_known_file(const char *path, uint32_t flags, uint32_t uid, uint32_t gid, uint32_t mode);

static int open_for_reading(const char *path, uint32_t flags) {
    uint32_t uid = 0, gid = 0, mode = 0;
    int rc = xfsmount_stat(path, &uid, &gid, &mode);
    return rc != KERR_OK ? rc : fdobjects_open_known_file(path, flags, uid, gid, mode);
}

int fdobjects_open_known_file(const char *path, uint32_t flags, uint32_t uid, uint32_t gid, uint32_t mode) {
    struct diskfile *d;
    struct file *f;
    if (!uspace_may_access(uid, gid, mode, ACCESS_READ)) {
        return KERR_ACCES;
    }
    d = diskfile_alloc();
    if (d == NULL) {
        return KERR_NOMEM;
    }
    copy_path(path, d->path, sizeof d->path);
    d->identity = reclock_identity(path);
    f = file_new(&diskfile_ops, d, flags);
    if (f == NULL) {
        *d = (struct diskfile){0};
        return KERR_NOMEM;
    }
    return fd_install(f);
}

/* Opens a regular file (or a directory), as the flags ask.
 *
 * **Writing is decided before the file is looked for**, because the stat
 * would otherwise fail with `ENOENT` on a file that does not exist yet — the
 * one case `O_CREAT` is for. The write path was once switched off after the
 * operator's SD card went from 8 root entries to 1116 with names that are not
 * text; the zero-length create at open and the chunked writes a Go `io.Copy`
 * makes were suspected. Both are clean (`minikern.chunked` does that sequence
 * on a fixture and the root gains one entry). What did it: those pushes ran
 * while CMD24 was timing out and the driver was issuing commands to a card
 * still programming — the defect `CMD13` polling now prevents. */
static int open_regular(const char *path, uint32_t flags, uint32_t create_mode) {
    bool directory;
    if ((flags & O_ACCMODE) != O_RDONLY) {
        klock_tag(KLOCK_TAG_STEP + 0x116u);
        return open_for_writing(path, flags, create_mode);
    }
    klock_tag(KLOCK_TAG_STEP + 0x117u);
    directory = is_directory(path);
    klock_tag(KLOCK_TAG_STEP + (directory ? 0x118u : 0x119u));
    return directory ? open_directory(path) : open_for_reading(path, flags);
}

/* ── a file opened for writing ─────────────────────────────────────────── */

/* A file being written: its directory, its name, and the bytes so far.
 *
 * **Buffered and committed on close**, which is the same trade `diskfile`
 * makes in the other direction — it reads a whole file into memory and hands
 * it out. The writer the filesystem exposes takes a complete file rather
 * than an offset and a length, so a descriptor that wrote through on every
 * `write` would rewrite the whole file per call: a Go `io.Copy` moves 32 KiB
 * at a time, so pushing a 3.5 MB binary would write 120 MB.
 *
 * What that costs, said plainly: a file is not on the card until the
 * descriptor is closed, so a crash in between loses it, and a file larger
 * than the buffer is refused rather than truncated. Both are acceptable for
 * what this is — a way to put a binary on the board — and neither is a
 * surprise a caller discovers from corrupt data.
 *
 * The path is split once, at open, because the filesystem wants a directory
 * and a leaf; splitting per write would do the same work repeatedly and
 * give two chances to disagree about where the separator is. */
/* A path split once, and how far the writer has got. **No buffer at all**:
 * each `write` goes straight to the filesystem at its offset.
 *
 * The first version held the whole file and committed on close, which meant
 * a 16 MiB allocation per open descriptor and wedged the service after one
 * file. An offset-taking writer already existed in the mount layer; it was
 * only root-relative, which is the single reason it was not used. */
#define WRITEFILE_PATH_MAX 256u

struct writefile {
    char dir[WRITEFILE_PATH_MAX];
    char leaf[WRITEFILE_PATH_MAX];
    char path[WRITEFILE_PATH_MAX * 2u]; /* dir and leaf together, for stat */
    uint64_t offset;
    bool readable; /* O_RDWR: reads go to the file at the offset too */
    uint64_t identity; /* reclock_identity of the path it was opened as */
    bool orphan; /* unlinked while open: removed at the last close */
    bool used;
    struct pagecache_file *pages; /* what it reads and writes (kernel/filepages.h); NULL: by path */
    struct xfsmount_made made; /* the file, when this open made it: named without its path at the close */
};

static struct writefile writefiles[FILES_MAX];

/* Splits a path into its directory and its final component. */
static int split_path(const char *path, char *dir, char *leaf) {
    uint32_t cut = 0, n = 0;
    for (uint32_t i = 0; path[i] != '\0'; i++) {
        if (path[i] == '/') {
            cut = i;
        }
        n = i + 1u;
    }
    if (n == 0 || path[n - 1u] == '/' || n - cut - 1u >= WRITEFILE_PATH_MAX ||
        cut + 1u >= WRITEFILE_PATH_MAX) {
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < cut; i++) {
        dir[i] = path[i];
    }
    dir[cut] = '\0';
    /* A file directly in the root has an empty directory part, which the
     * filesystem spells "/" and not "". Getting this wrong produced
     * `//pushed.txt` in a diagnostic, which was the clue that the two
     * halves disagreed about who owns the separator. */
    if (cut == 0) {
        dir[0] = '/';
        dir[1] = '\0';
    }
    for (uint32_t i = 0; i < n - cut - 1u; i++) {
        leaf[i] = path[cut + 1u + i];
    }
    leaf[n - cut - 1u] = '\0';
    return KERR_OK;
}

static void copy_path(const char *from, char *to, uint32_t room) {
    uint32_t i = 0;
    while (from[i] != '\0' && i + 1u < room) {
        to[i] = from[i];
        i++;
    }
    to[i] = '\0';
}

/* How much of a write is staged in the kernel at once. */
#define WRITE_BOUNCE 65536u /* the cache's gather run (16 x 4 KiB): one card write per chunk */

/* Writes n bytes of the caller's buffer at w's offset **through a kernel
 * copy**, a chunk at a time: a write over netfs sleeps while the reply
 * comes back, and the caller's buffer must not be read after that (a
 * sibling thread may have unmapped it). */
static int write_bounced(struct writefile *w, const void *buf, uint32_t n, uint64_t at) {
    uint8_t *bounce = kzalloc(n < WRITE_BOUNCE ? (n == 0 ? 1u : n) : WRITE_BOUNCE);
    uint32_t done = 0;
    int rc = bounce == NULL ? KERR_NOMEM : KERR_OK;
    if (rc == KERR_OK && n == 0) {
        rc = xfsmount_write_at(w->dir, w->leaf, at, NULL, 0);
    }
    while (rc == KERR_OK && done < n) {
        uint32_t chunk = n - done < WRITE_BOUNCE ? n - done : WRITE_BOUNCE;
        rc = uspace_copy_in(bounce, (virt_t)(uintptr_t)buf + done, chunk) == KERR_OK
                 ? xfsmount_write_at(w->dir, w->leaf, at + done, bounce, chunk)
                 : KERR_FAULT;
        done += chunk;
    }
    kfree(bounce);
    return rc;
}

/* n bytes of the caller's at `at`: into the file's pages, or by path for a
 * file that has none. KERR_OK or an error. */
static int write_at(struct writefile *w, const void *buf, uint32_t n, uint64_t at) {
    int32_t rc;
    if (w->pages == NULL) {
        return write_bounced(w, buf, n, at);
    }
    rc = filepages_write(w->pages, buf, n, at);
    return rc < 0 ? rc : KERR_OK;
}

/* Up to n bytes at `at` into the caller's buffer, the same two ways. */
static int32_t read_at(const struct writefile *w, void *buf, uint32_t n, uint64_t at) {
    return w->pages != NULL ? filepages_read(w->pages, buf, n, at) : read_path_bounced(w->path, buf, n, at);
}

static int32_t writefile_write(struct file *f, const void *buf, uint32_t n) {
    struct writefile *w = f->priv;
    int rc;
    if (w == NULL) {
        return KERR_BADF;
    }
    if ((f->flags & O_APPEND) != 0) {
        /* **The end as it is now**, not as it was at open: another writer
         * may have grown the file since, and appending means after it. */
        uint32_t mode = 0, nlink = 0;
        uint64_t size = 0;
        rc = w->pages != NULL ? filepages_size(w->pages, &size)
                              : xfsmount_stat_full(w->path, &mode, &size, &nlink);
        if (rc != KERR_OK) {
            return rc;
        }
        w->offset = size;
    }
    rc = write_at(w, buf, n, w->offset);
    if (rc != KERR_OK) {
        return rc;
    }
    w->offset += n;
    return (int32_t)n;
}

/* Reads n bytes at `at` into the caller's buffer **through a kernel copy**,
 * for the reason `write_bounced` writes through one: the read can sleep on
 * the network, and the caller's mapping may be gone when it returns. */
static int32_t read_path_bounced(const char *path, void *buf, uint32_t n, uint64_t at) {
    uint8_t *bounce = kzalloc(n < WRITE_BOUNCE ? (n == 0 ? 1u : n) : WRITE_BOUNCE);
    uint32_t done = 0;
    int rc = bounce == NULL ? KERR_NOMEM : KERR_OK;
    while (rc == KERR_OK && done < n) {
        uint32_t chunk = n - done < WRITE_BOUNCE ? n - done : WRITE_BOUNCE, got = 0;
        rc = xfsmount_read_path_at(path, at + done, bounce, chunk, &got);
        if (rc == KERR_OK && got > 0 &&
            uspace_copy_out((virt_t)(uintptr_t)buf + done, bounce, got) != KERR_OK) {
            rc = KERR_FAULT;
        }
        done += rc == KERR_OK ? got : 0u;
        if (got < chunk) {
            break; /* the end of the file */
        }
    }
    kfree(bounce);
    return rc != KERR_OK ? rc : (int32_t)done;
}

/* A read-write descriptor reads the file at its offset; one opened for
 * writing only refuses, as Linux does. It used to refuse both, so SQLite —
 * which opens its database `O_RDWR` and reads it a page at a time — could
 * not read a byte of a database it had just written. */
static int32_t writefile_read(struct file *f, void *buf, uint32_t n) {
    struct writefile *w = f->priv;
    int32_t got;
    if (w == NULL || !w->readable) {
        return KERR_BADF;
    }
    got = read_at(w, buf, n, w->offset);
    w->offset += got > 0 ? (uint64_t)got : 0u;
    return got;
}

static int32_t writefile_pread(struct file *f, void *buf, uint32_t n, uint64_t off) {
    const struct writefile *w = f->priv;
    return w == NULL || !w->readable ? KERR_BADF : read_at(w, buf, n, off);
}

/* `pwrite64`: at `off` and nowhere else — Linux ignores O_APPEND here only
 * through a long-standing bug, and nothing on this board appends this way. */
static int32_t writefile_pwrite(struct file *f, const void *buf, uint32_t n, uint64_t off) {
    struct writefile *w = f->priv;
    int rc = w == NULL ? KERR_BADF : write_at(w, buf, n, off);
    return rc != KERR_OK ? rc : (int32_t)n;
}

/* ── unlinked while open ───────────────────────────────────────────────
 *
 * A descriptor here holds a path, not an inode, so a file removed while a
 * writer has it open would be CREATED AGAIN by the next write or
 * `ftruncate` — the name a program just removed coming back. The answer is
 * NFS's "silly rename": the file moves to a hidden name beside it, every
 * descriptor follows, and the last close removes it. */
#define ORPHAN_PREFIX ".deleted-"

static bool same_path(const char *a, const char *b);

static uint32_t orphans_made;

/* How many write descriptors hold `path`. */
/* **The slots in use end somewhere, and a look for a path stops there** (the file-operations investigation,
 * 2027-01-01: removing a file walked all 2,048 slots of both tables, two megabytes of them, to learn that
 * nobody had it open: 78 us). Each table keeps the end of its used slots: raised when a slot is claimed,
 * lowered here past the free ones at its top. */
static void lower_the_ends(void) {
    while (writefiles_end > 0 && !writefiles[writefiles_end - 1u].used) {
        writefiles_end--;
    }
    while (diskfiles_end > 0 && !diskfiles[diskfiles_end - 1u].used) {
        diskfiles_end--;
    }
}

static uint32_t writers_of(const char *path) {
    uint32_t n = 0;
    lower_the_ends();
    for (uint32_t i = 0; i < writefiles_end; i++) {
        n += writefiles[i].used && same_path(writefiles[i].path, path) ? 1u : 0u;
    }
    for (uint32_t i = 0; i < diskfiles_end; i++) {
        n += diskfiles[i].used && same_path(diskfiles[i].path, path) ? 1u : 0u;
    }
    return n;
}

uint32_t fdobjects_writers_of(const char *path) {
    uint32_t n = 0;
    lower_the_ends();
    for (uint32_t i = 0; i < writefiles_end; i++) {
        n += writefiles[i].used && same_path(writefiles[i].path, path) ? 1u : 0u;
    }
    return n;
}

/* Appends text at out[*at], within room. */
static void append_text(char *out, uint32_t *at, uint32_t room, const char *text) {
    for (uint32_t i = 0; text[i] != '\0' && *at + 1u < room; i++) {
        out[(*at)++] = text[i];
    }
    out[*at] = '\0';
}

/* The hidden name `path` moves to: its directory, ".deleted-<n>". */
/* noinline: its two halves and the caller's name must not share one frame. */
__attribute__((noinline)) static int orphan_name(const char *path,
                                                char out[WRITEFILE_PATH_MAX * 2u]) {
    char dir[WRITEFILE_PATH_MAX], leaf[WRITEFILE_PATH_MAX], number[12];
    uint32_t n = ++orphans_made, at = 0, d = sizeof number - 1u;
    if (split_path(path, dir, leaf) != KERR_OK) {
        return KERR_INVAL;
    }
    number[d] = '\0';
    do {
        number[--d] = (char)('0' + n % 10u);
        n /= 10u;
    } while (n != 0 && d > 0);
    append_text(out, &at, WRITEFILE_PATH_MAX * 2u, dir);
    append_text(out, &at, WRITEFILE_PATH_MAX * 2u, at == 1u && out[0] == '/' ? "" : "/");
    append_text(out, &at, WRITEFILE_PATH_MAX * 2u, ORPHAN_PREFIX);
    append_text(out, &at, WRITEFILE_PATH_MAX * 2u, number + d);
    return KERR_OK;
}

/* Points every writer of `from` at `to`, marking them orphans. */
__attribute__((noinline)) static void follow_orphan(const char *from, const char *to) {
    char was[WRITEFILE_PATH_MAX * 2u];
    copy_path(from, was, sizeof was);
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        struct writefile *w = &writefiles[i];
        if (w->used && same_path(w->path, was) && split_path(to, w->dir, w->leaf) == KERR_OK) {
            copy_path(to, w->path, sizeof w->path);
            w->orphan = true;
        }
        if (diskfiles[i].used && same_path(diskfiles[i].path, was)) {
            copy_path(to, diskfiles[i].path, sizeof diskfiles[i].path);
            diskfiles[i].orphan = true;
        }
    }
}

int fdobjects_unlink(const char *path) {
    char hidden[WRITEFILE_PATH_MAX * 2u];
    int rc;
    if (KCOST(KCOST_UNLINKAT_WRITERS, writers_of(path)) == 0) {
        return xfsmount_unlink_path(path);
    }
    rc = orphan_name(path, hidden);
    rc = rc != KERR_OK ? rc : xfsmount_rename_path(path, hidden);
    if (rc == KERR_OK) {
        follow_orphan(path, hidden);
    }
    /* **The last holder may have closed during the rename**, which can
     * sleep (netfs) and let the lock go: it was released before it was
     * marked an orphan, so nothing would ever remove the hidden name — a
     * `.deleted-N` left for good and its directory never empty again. */
    if (rc == KERR_OK && writers_of(hidden) == 0) {
        (void)xfsmount_unlink_path(hidden);
    }
    return rc;
}

/* Whether a directory entry is such a hidden, removed-while-open file. */
static bool fdobjects_is_orphan_name(const char *name, uint32_t len) {
    uint32_t p = sizeof ORPHAN_PREFIX - 1u;
    for (uint32_t i = 0; i < p; i++) {
        if (i >= len || name[i] != ORPHAN_PREFIX[i]) {
            return false;
        }
    }
    return len > p;
}

/* The slot is given up first and what the steps below need is taken out of
 * it: each of them may sleep, and an open may claim the slot meanwhile.
 * **A removed file's last close removes it before its pages are let go**,
 * so that nothing of it is written first; any other close writes the pages
 * to the filesystem and only then tells the file cache, which reads there. */
static void release_writefile(struct writefile *w) {
    char path[WRITEFILE_PATH_MAX * 2u];
    struct pagecache_file *pages = w->pages;
    struct xfsmount_made made = w->made;
    bool orphan = w->orphan;
    copy_path(w->path, path, sizeof path);
    *w = (struct writefile){0};
    if (orphan && writers_of(path) == 0) {
        (void)xfsmount_unlink_path(path); /* the last close of a removed file */
    }
    KCOST_VOID(KCOST_RELEASE_PAGES, filepages_close(pages));
    /* What was cached while it wrote is older than the file. */
    if (made.ino != 0) {
        KCOST_VOID(KCOST_RELEASE_FORGET, filecache_forget_file(made.volume, made.ino));
    } else {
        KCOST_VOID(KCOST_RELEASE_FORGET, filecache_forget_path(path));
    }
}

static void writefile_release(struct file *f) {
    struct writefile *w = f->priv;
    if (w == NULL) {
        return;
    }
    release_writefile(w);
}

static const struct file_ops writefile_ops = {
    .read = writefile_read,
    .write = writefile_write,
    .release = writefile_release,
    .pread = writefile_pread,
    .pwrite = writefile_pwrite,
};

/* Opens a path for writing, creating the file at once.
 *
 * **Created on open rather than on the first write**, so that a program
 * which opens a file and writes nothing still leaves an empty file — which
 * is what `O_CREAT` means and what every caller assumes. `O_TRUNC` empties
 * an existing file and `O_APPEND` writes at its end; both were ignored, so
 * every open wrote from byte 0 over what was there — QuokkaOS's service
 * logs, opened for appending, kept only their last write. */
/* Whether `path` may be opened for writing with these flags: write
 * permission (perm.h), O_CREAT needed to create, O_EXCL refusing an
 * existing file, and no directories. */
static int writable_open(const char *path, uint32_t flags, bool *existed) {
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    bool exists = false;
    int rc = perm_may_write(path, &exists);
    *existed = exists;
    if (rc != KERR_OK) {
        return rc;
    }
    if (!exists) {
        return (flags & O_CREAT) != 0 ? KERR_OK : KERR_NOENT;
    }
    if ((flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) {
        return KERR_EXIST;
    }
    rc = xfsmount_stat_full(path, &mode, &size, &nlink);
    return rc == KERR_OK && (mode & 0170000u) == 0040000u ? KERR_ISDIR : rc;
}

/* A free writefile slot, claimed at once (the create below can sleep). */
static struct writefile *writefile_claim(void) {
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (!writefiles[i].used) {
            writefiles[i].used = true;
            writefiles_end = i + 1u > writefiles_end ? i + 1u : writefiles_end;
            return &writefiles[i];
        }
    }
    return NULL;
}

/* **A new file gets the mode its creator asked for**, less the umask, as
 * Linux's does. It used to get 0666 less the umask whatever was asked, so a
 * key file a program created 0600 came out readable by everyone — a
 * security property the program had stated and the kernel dropped. */
static int apply_create_mode(const char *path, bool existed, uint32_t mode) {
    uint32_t want = xfsmount_create_permissions(mode & 07777u);
    int rc;
    if (existed || want == xfsmount_create_permissions(0666u)) {
        return KERR_OK; /* an existing file keeps its mode; 0666 is the default */
    }
    rc = xfsmount_chmod_path(path, want);
    /* A filesystem that keeps no modes (FAT, at /boot) answers EPERM to a
     * chmod: the file is created as that filesystem makes files, which is
     * what Linux's vfat does with a create's mode too. */
    return rc == KERR_PERM || rc == KERR_NOTSUP ? KERR_OK : rc;
}

/* The path of a file open for writing that may be read too (O_RDWR), or
 * NULL; *is_writer says whether f is open for writing at all. */
static const char *readable_writer_path(const struct file *f, bool *is_writer) {
    const struct writefile *w = f->priv;
    *is_writer = f->ops == &writefile_ops;
    return *is_writer && w->readable ? w->path : NULL;
}

/* The file there for the descriptor: **a new one made whole in one transaction**, with its mode and empty
 * (`xfsmount_make_file`); one that exists, or one on another filesystem, the three steps there always were
 * (made if it is not there, truncated if asked, its mode set if it was new). */
static int made_or_opened(const struct writefile *w, const char *path, uint32_t flags, bool existed, uint32_t mode,
                          struct xfsmount_made *what) {
    bool made = false;
    int rc = existed ? KERR_NOTSUP
                     : KCOST(KCOST_OPENW_CREATE, xfsmount_make_file(w->dir, w->leaf, xfsmount_create_permissions(mode & 07777u), NULL, &made, what));
    if (rc == KERR_OK && made) {
        return KERR_OK;
    }
    if (rc != KERR_OK && rc != KERR_NOTSUP) {
        return rc;
    }
    rc = xfsmount_write_at(w->dir, w->leaf, 0, NULL, 0);
    rc = rc != KERR_OK || (flags & O_TRUNC) == 0 ? rc : KCOST(KCOST_OPENW_TRUNCATE, xfsmount_truncate_path(path, 0));
    return rc != KERR_OK ? rc : KCOST(KCOST_OPENW_MODE, apply_create_mode(path, existed, mode));
}

/* Adding a name to a directory: write and search permission on it (perm.h's `perm_may_change_entry`). */
static bool may_add_a_name(uint32_t uid, uint32_t gid, uint32_t mode) {
    return uspace_may_access(uid, gid, mode, ACCESS_WRITE | ACCESS_EXEC);
}

/* **A file that is not there is made at once, its directory asked for leave by the call that makes it**
 * (2027-01-02). An open that creates first asked whether the name was there and whether the directory may
 * be written, two walks of the path, and then made the file with a third. `*made` false with KERR_OK: the
 * name is there already, or the path is not on this kernel's XFS, and the open goes on as before. */
static int made_with_leave(const struct writefile *w, uint32_t mode, bool *made, struct xfsmount_made *what) {
    int rc = KCOST(KCOST_OPENW_CREATE, xfsmount_make_file(w->dir, w->leaf, xfsmount_create_permissions(mode & 07777u),
                                                           may_add_a_name, made, what));
    return rc == KERR_NOTSUP ? KERR_OK : rc;
}

/* An open for writing of a file that is there (or on another filesystem): its leave asked, what was cached
 * of it forgotten, and made or cut as the flags say. */
static int opened_as_before(const struct writefile *w, const char *path, uint32_t flags, uint32_t mode, bool *existed,
                            struct xfsmount_made *what) {
    int rc = KCOST(KCOST_OPENW_MAY_WRITE, writable_open(path, flags, existed));
    if (rc != KERR_OK) {
        return rc;
    }
    KCOST_VOID(KCOST_OPENW_FORGET_CACHED, filecache_forget_path(path));
    return made_or_opened(w, path, flags, *existed, mode, what);
}

static int open_for_writing(const char *path, uint32_t flags, uint32_t mode) {
    struct writefile *w;
    struct file *f;
    struct xfsmount_made what = {0};
    bool existed = false, made = false;
    int rc;
    w = writefile_claim();
    if (w == NULL) {
        return KERR_NOMEM;
    }
    rc = split_path(path, w->dir, w->leaf) != KERR_OK ? KERR_INVAL : KERR_OK;
    if (rc == KERR_OK && (flags & O_CREAT) != 0) {
        rc = made_with_leave(w, mode, &made, &what);
    }
    if (rc == KERR_OK && !made) {
        rc = opened_as_before(w, path, flags, mode, &existed, &what);
    }
    f = rc == KERR_OK ? file_new(&writefile_ops, w, flags & (O_ACCMODE | O_APPEND | O_NONBLOCK | O_CLOEXEC)) : NULL;
    if (f == NULL) {
        w->used = false;
        return rc != KERR_OK ? rc : KERR_NOMEM;
    }
    copy_path(path, w->path, sizeof w->path);
    w->made = what;
    w->offset = 0;
    w->readable = (flags & O_ACCMODE) == O_RDWR;
    w->identity = reclock_identity(path);
    /* None for a file that is not on this kernel's XFS. A file this open made is known already: new, empty,
     * a regular file (2027-01-02: it was looked up by its path twice more to learn that, 21 us). */
    (void)KCOST(KCOST_OPENW_PAGES, what.ino != 0 ? filepages_open_new(what.volume, what.ino, &w->pages)
                                                  : filepages_open(path, &w->pages));
    return fd_install(f);
}

/* ── a directory, as a descriptor ──────────────────────────────────────── */

/* An open directory: the path it names and how far a reader has got.
 *
 * **The cursor is a count of entries handed over, not a byte offset.** A
 * `getdents64` reply is a sequence of variable-length records, so a byte
 * offset into one reply means nothing on the next call — and the filesystem
 * walks a directory by callback rather than by index, which is why each call
 * re-walks and skips. That is O(n²) over a directory read in full, and the
 * right trade here: directories on this board are tens of entries, and the
 * alternative is holding a snapshot of every open directory in kernel memory
 * for as long as a descriptor lives.
 *
 * The path is kept because the filesystem resolves by name; there is no
 * inode handle to hold, and holding one would have to be invalidated by
 * every write. */
#define DIRFILE_PATH_MAX 256u

struct dirfile {
    char path[DIRFILE_PATH_MAX];
    uint32_t handed_over;
    bool used;
};

static struct dirfile dirfiles[FILES_MAX];

static struct dirfile *dirfile_alloc(const char *path) {
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (dirfiles[i].used) {
            continue;
        }
        {
            uint32_t n = 0;
            while (path[n] != '\0' && n + 1u < DIRFILE_PATH_MAX) {
                dirfiles[i].path[n] = path[n];
                n++;
            }
            if (path[n] != '\0') {
                return NULL; /* too long to remember; refused rather than cut */
            }
            dirfiles[i].path[n] = '\0';
        }
        dirfiles[i].handed_over = 0;
        dirfiles[i].used = true;
        return &dirfiles[i];
    }
    return NULL;
}

/* `struct linux_dirent64`, by offset rather than as a struct — the same
 * reasoning as `struct stat` in `syscall.c`: a declaration here would have
 * to match the ABI's padding exactly, and the one time that was assumed
 * rather than laid out, a Go runtime read a field half a field late. */
#define DIRENT_INO 0u
#define DIRENT_OFF 8u
#define DIRENT_RECLEN 16u
#define DIRENT_TYPE 18u
#define DIRENT_NAME 19u
#define DIRENT_FIXED 19u
#define DT_DIR 4u
#define DT_REG 8u
#define DT_UNKNOWN 0u
#define DT_LNK 10u
#define DT_CHR 2u

/* What one `getdents64` call is filling. */
struct dirent_fill {
    uint8_t *at;
    uint32_t room;
    uint32_t used;
    uint32_t skip;
    uint32_t seen;
    bool full;
};

static void put_le16(uint8_t *at, uint16_t v) {
    at[0] = (uint8_t)v;
    at[1] = (uint8_t)(v >> 8);
}

static void put_le64(uint8_t *at, uint64_t v) {
    for (uint32_t i = 0; i < 8u; i++) {
        at[i] = (uint8_t)(v >> (i * 8u));
    }
}

/* The filesystem's type byte as getdents's `d_type`. A symbolic link left
 * UNKNOWN made a caller stat it — and stat follows it, so a link was
 * reported as the file it names and copied as one. */
static uint8_t dirent_type(uint8_t ft) {
    switch (ft) {
    case XFS_DIR3_FT_DIR: return (uint8_t)DT_DIR;
    case XFS_DIR3_FT_REG: return (uint8_t)DT_REG;
    case XFS_DIR3_FT_SYMLINK: return (uint8_t)DT_LNK;
    case XFS_DIR3_FT_CHRDEV: return (uint8_t)DT_CHR;
    default: return (uint8_t)DT_UNKNOWN;
    }
}

/* Appends one entry, or marks the buffer full.
 *
 * **A record that does not fit is not written at all**, and the entry is not
 * counted as handed over — so the next call starts with it. A partial record
 * would be read as a complete one with a wrong length, which is how a reader
 * walks off the end of its own buffer. */
/* One `linux_dirent64` record of `reclen` bytes at `rec`. `d_off` is "where
 * to resume", and a count of entries (`seen`) is exactly that here: a reader
 * that seeks by it gets the same place back. The type is the filesystem's own
 * byte, mapped; a filesystem without `ftype` reports UNKNOWN for everything,
 * and passing that through is right — inventing `DT_REG` would make every
 * directory on such a filesystem look like a file. */
static void put_dirent_record(uint8_t *rec, const struct xfs_dirent *entry, uint64_t seen,
                              uint32_t reclen) {
    for (uint32_t i = 0; i < reclen; i++) {
        rec[i] = 0;
    }
    put_le64(rec + DIRENT_INO, entry->ino);
    put_le64(rec + DIRENT_OFF, seen);
    put_le16(rec + DIRENT_RECLEN, (uint16_t)reclen);
    rec[DIRENT_TYPE] = dirent_type(entry->type);
    for (uint32_t i = 0; i < entry->name_len; i++) {
        rec[DIRENT_NAME + i] = (uint8_t)entry->name[i];
    }
}

static int add_dirent(void *self, const struct xfs_dirent *entry) {
    struct dirent_fill *f = self;
    uint32_t reclen;
    uint32_t namelen = entry->name_len;
    if (fdobjects_is_orphan_name(entry->name, namelen)) {
        return 0; /* a removed file still open somewhere: not a name any more */
    }
    f->seen++;
    if (f->seen <= f->skip) {
        return 0; /* already handed to an earlier call */
    }
    if (namelen > 255u) {
        return 0; /* a name this reader cannot represent: skipped, not fatal */
    }
    /* Rounded up to eight, which the ABI requires: a reader steps by
     * `d_reclen` and an unaligned record misaligns every one after it. */
    reclen = (DIRENT_FIXED + namelen + 1u + 7u) & ~7u;
    if (f->used + reclen > f->room) {
        f->full = true;
        return 1; /* stop the walk; the rest is for the next call */
    }
    put_dirent_record(f->at + f->used, entry, f->seen, reclen);
    f->used += reclen;
    return 0;
}

static int32_t dirfile_read(struct file *f, void *buf, uint32_t n) {
    (void)f;
    (void)buf;
    (void)n;
    /* A directory is read with `getdents64`, not with `read`. Linux answers
     * `EISDIR` here and so does this: a program that reads a directory as
     * bytes is doing something that has not worked since the 1980s. */
    return KERR_ISDIR;
}

static int32_t dirfile_write_refused(struct file *f, const void *buf, uint32_t n) {
    (void)f;
    (void)buf;
    (void)n;
    return KERR_ISDIR;
}

static void dirfile_release(struct file *f) {
    struct dirfile *d = f->priv;
    if (d != NULL) {
        d->used = false;
    }
}

/* `FITRIM`, `_IOWR('X', 121, struct fstrim_range)`: what `fstrim` sends
 * the mount point it opened. */
#define FITRIM 0xc0185879u

struct fstrim_range {
    uint64_t start;
    uint64_t len;    /* in: the range; out: the bytes trimmed */
    uint64_t minlen;
};

/* `XFSCHECK`, `_IOR('X', 240, struct xfscheck_report)`: **minikern's own**,
 * the live check (ROADMAP §3 L2) of the volume a directory is on. Linux has
 * no such request; the number is outside the range its XFS uses, and the
 * size in it (288) makes any accidental match with a Linux request refuse.
 *
 * Why an `ioctl` on a directory rather than a `/proc` file read: the check is
 * an action — seconds to minutes of the device's time, under the volume lock —
 * and a file whose read starts it would run it for every `grep -r /proc` and
 * every reader of a listing. As a request it is explicit, picks its volume by
 * the descriptor (any XFS volume, not only the root), and is refused without
 * `CAP_SYS_ADMIN` exactly as `FITRIM` beside it is. */
#define XFSCHECK 0x812058f0u

/* `XFSREPAIR`, `_IOR('X', 241, struct xfscheck_report)`: the live repair
 * (ROADMAP §3 L3) of the same volume, its report in the same shape — the
 * check's counts are what was repaired. `CAP_SYS_ADMIN`. */
#define XFSREPAIR 0x812058f1u

/* What the check found, as user space reads it: every field 64-bit,
 * little-endian, in this order (userland/quokkaos/cmd/xfscheck reads it so). */
#define XFSCHECK_COUNTS 21u
#define XFSCHECK_REFUSED 104u

struct xfscheck_report {
    int64_t rc;     /* 0 nothing found, -EUCLEAN found, else the check did not finish */
    uint64_t fixes; /* what a repair would change (xfs_repair_fixes) */
    uint64_t counts[XFSCHECK_COUNTS]; /* struct xfs_repair_report's counts, in its order */
    char refused[XFSCHECK_REFUSED];   /* why it stopped, NUL-terminated; empty if it did not */
};

/* The report as user space reads it. */
static void put_check_report(const struct xfs_repair_report *r, int rc,
                             struct xfscheck_report *out) {
    const uint64_t counts[XFSCHECK_COUNTS] = {
        r->header_faults,     r->groups_damaged,   r->groups_rebuilt,   r->chunks_found,
        r->records_salvaged,  r->inodes_unfound,   r->chunks,           r->inodes_checked,
        r->inodes_bad,        r->free_inodes_reset, r->extents_freed,   r->blocks_freed,
        r->files_recovered,   r->blocks_recovered, r->dirs_salvaged,    r->entries_salvaged,
        r->entries_removed,   r->orphans_linked,   r->nlinks_fixed,     r->dotdot_fixed,
        r->arena_needed};
    *out = (struct xfscheck_report){.rc = rc, .fixes = xfs_repair_fixes(r)};
    for (uint32_t i = 0; i < XFSCHECK_COUNTS; i++) {
        out->counts[i] = counts[i];
    }
    for (uint32_t i = 0; r->refused != NULL && r->refused[i] != '\0' &&
                         i + 1u < XFSCHECK_REFUSED; i++) {
        out->refused[i] = r->refused[i];
    }
}

/* The check (or the repair) of `d`'s volume, its report copied out. The
 * user's buffer is proved writable first: a bad pointer is refused before
 * minutes of work, not after. KERR_OK whenever it ran — the outcome is `rc`. */
static int32_t check_ioctl(const struct dirfile *d, virt_t arg, bool repair) {
    struct xfscheck_report out;
    struct xfs_repair_report r;
    int rc;
    out = (struct xfscheck_report){0};
    if (uspace_copy_out(arg, &out, sizeof out) != KERR_OK) {
        return KERR_FAULT;
    }
    rc = repair ? xfsmount_repair(d->path, &r) : xfsmount_check(d->path, &r);
    if (rc == KERR_NOTSUP || rc == KERR_NODEV || rc == KERR_BUSY) {
        return rc; /* nothing ran */
    }
    kprintf("xfs: live %s of %s: rc %d, %llu to repair; %llu entries without the lock, "
            "%llu out of order\n", repair ? "repair" : "check", d->path, rc, (unsigned long long)xfs_repair_fixes(&r),
            (unsigned long long)xfs_unlocked_entries(),
            (unsigned long long)xfs_lock_order_violations());
    put_check_report(&r, rc, &out);
    return uspace_copy_out(arg, &out, sizeof out) == KERR_OK ? KERR_OK : KERR_FAULT;
}

static int32_t trim_ioctl(const struct dirfile *d, virt_t arg) {
    struct fstrim_range r;
    uint64_t trimmed = 0;
    int rc;
    if (uspace_copy_in(&r, arg, sizeof r) != KERR_OK) {
        return KERR_FAULT;
    }
    rc = xfsmount_trim(d->path, r.start, r.len, r.minlen, &trimmed);
    r.len = trimmed;
    if (rc == KERR_OK && uspace_copy_out(arg, &r, sizeof r) != KERR_OK) {
        return KERR_FAULT;
    }
    return rc;
}

/* A directory answers `FITRIM`, `XFSCHECK` and `XFSREPAIR` for the volume it
 * is on, and nothing else. `CAP_SYS_ADMIN` for all three, as on Linux for
 * `FITRIM`: telling a drive to forget blocks, or holding writers off a volume
 * for a check or a repair, is the administrator's call and costs every other
 * user the device's time. */
static int32_t dirfile_ioctl(struct file *f, uint32_t request, virt_t arg) {
    const struct dirfile *d = f->priv;
    bool known = request == FITRIM || request == XFSCHECK || request == XFSREPAIR;
    if (!known) {
        return KERR_NOTTY;
    }
    if (!uspace_capable(CAP_SYS_ADMIN)) {
        return KERR_PERM;
    }
    switch (request) {
    case FITRIM:
        return trim_ioctl(d, arg);
    case XFSCHECK:
        return check_ioctl(d, arg, false);
    default:
        return check_ioctl(d, arg, true);
    }
}

static const struct file_ops dirfile_ops = {
    .read = dirfile_read,
    .write = dirfile_write_refused,
    .ioctl = dirfile_ioctl,
    .release = dirfile_release,
};

const char *fdobjects_dir_path(const struct file *f) {
    const struct dirfile *d = f == NULL ? NULL : f->priv;
    return f != NULL && f->ops == &dirfile_ops && d != NULL ? d->path : NULL;
}

int32_t fdobjects_getdents(struct file *f, void *buf, uint32_t room) {
    struct dirfile *d = f == NULL ? NULL : f->priv;
    struct dirent_fill fill = {0};
    int rc;
    if (f == NULL || f->ops != &dirfile_ops || d == NULL) {
        return KERR_NOTDIR;
    }
    fill.at = buf;
    fill.room = room;
    fill.skip = d->handed_over;
    rc = xfsmount_list(d->path, add_dirent, &fill);
    /* A walk stopped by a full buffer is not a failure: `add_dirent`
     * returning non-zero is how `xfs_dir_list` is told to stop, and that is
     * the same signal a real error uses — so the buffer's own flag is what
     * distinguishes them. */
    if (rc != KERR_OK && !fill.full) {
        return rc;
    }
    if (fill.full && fill.used == 0) {
        return KERR_INVAL; /* no room for even one: not the end of the directory */
    }
    d->handed_over = fill.seen - (fill.full ? 1u : 0u);
    return (int32_t)fill.used;
}

/* Opens a directory, for `getdents64`. */
static int open_directory(const char *path) {
    struct dirfile *d = dirfile_alloc(path);
    struct file *f;
    if (d == NULL) {
        return KERR_NOMEM;
    }
    f = file_new(&dirfile_ops, d, O_RDONLY);
    if (f == NULL) {
        d->used = false;
        return KERR_NOMEM;
    }
    return fd_install(f);
}

static bool same_path(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

/* A snapshot file: `room` bytes filled by `fill`, its own per descriptor. */
static int open_snapshot(const struct file_ops *ops, uint32_t room, const char *path,
                         int (*fill)(const char *path, struct snapshot *snap, uint32_t room),
                         uint32_t flags) {
    struct snapshot *snap = kzalloc((uint32_t)sizeof *snap + room);
    struct file *f;
    int rc;
    if (snap == NULL) {
        return KERR_NOMEM;
    }
    rc = fill(path, snap, room);
    f = rc == KERR_OK ? file_new(ops, snap, flags) : NULL;
    if (f == NULL) {
        kfree(snap);
        return rc != KERR_OK ? rc : KERR_NOMEM;
    }
    return fd_install(f);
}

static int fill_klog(const char *path, struct snapshot *snap, uint32_t room) {
    (void)path;
    snap->len = klog_tail(snap->text, room);
    return KERR_OK;
}

static int fill_proc(const char *path, struct snapshot *snap, uint32_t room) {
    return procfs_generate(path, snap->text, room, &snap->len) == KERR_OK ? KERR_OK : KERR_NOENT;
}

uint32_t fdobjects_resolv_bytes(void) {
    static union {
        struct snapshot snap;
        char room[sizeof(struct snapshot) + RESOLV_SNAPSHOT_BYTES];
    } sizing;
    sizing.snap.len = 0;
    sizing.snap.offset = 0;
    fill_resolv_snapshot(&sizing.snap);
    return sizing.snap.len;
}

static int fill_resolv(const char *path, struct snapshot *snap, uint32_t room) {
    (void)path;
    (void)room;
    fill_resolv_snapshot(snap);
    return KERR_OK;
}

/* The kernel's own device objects by path, or NULL. */
static const struct file_ops *device_ops(const char *path) {
    if (same_path(path, "/dev/null")) {
        return &null_ops;
    }
    if (same_path(path, "/dev/zero")) {
        return &zero_ops;
    }
    if (same_path(path, "/dev/urandom") || same_path(path, "/dev/random")) {
        return &random_ops;
    }
    return same_path(path, "/dev/console") || same_path(path, "/dev/tty") ? &console_ops : NULL;
}

/* The pseudo-terminal paths: `/dev/ptmx`, `/dev/pts/<n>`, and `/dev/tty`
 * for a session a pseudo-terminal controls. KERR_NXIO for anything else,
 * `/dev/tty` included when the console is the caller's terminal. */
static int open_pty_path(const char *path, uint32_t flags) {
    if (same_path(path, "/dev/ptmx")) {
        return pty_open_master(flags);
    }
    if (pty_is_slave_path(path)) {
        return pty_open_slave_path(path, flags);
    }
    return same_path(path, "/dev/tty") ? pty_open_controlling(flags) : KERR_NXIO;
}

int fdobjects_open_path_mode(const char *path, uint32_t flags, uint32_t mode) {
    const struct file_ops *ops = device_ops(path);
    struct file *f;
    int device, pty = open_pty_path(path, flags);
    if (pty != KERR_NXIO) {
        return pty;
    }
    klock_tag(KLOCK_TAG_STEP + 0x114u); /* an open's breadcrumbs go on (syscall.c has 0x111 to 0x113) */
    device = chardev_open(path, flags);
    klock_tag(KLOCK_TAG_STEP + 0x115u);
    if (device != KERR_NXIO) {
        return device;
    }
    if (ops != NULL) {
        f = file_new(ops, NULL, flags);
        return f == NULL ? KERR_NOMEM : fd_install(f);
    }
    if (same_path(path, "/dev/virtual/kernel_logger")) {
        return open_snapshot(&klog_ops, KLOG_SNAPSHOT_BYTES, path, fill_klog, flags);
    }
    if (procfs_has(path)) {
        return open_snapshot(procfs_task(path).part == TASK_COMM ? &comm_ops
                             : procfs_writer_for(path, my_pid()) != NULL ? &proc_write_ops
                                                               : &procfile_ops,
                             PROCFS_MAX_BYTES, path, fill_proc, flags);
    }
    if (same_path(path, "/etc/resolv.conf")) {
        /* **The filesystem first.** An operator's own file is a decision
         * this kernel cannot see and must not override; the synthesised one
         * is for when there is none, which on a DHCP-configured machine
         * with a read-only root is every boot. */
        int real = open_regular(path, flags, mode);
        return real >= 0 ? real
                         : open_snapshot(&resolv_ops, RESOLV_SNAPSHOT_BYTES, path, fill_resolv, flags);
    }
    return open_regular(path, flags, mode);
}

/* ── a pipe ─────────────────────────────────────────────────────────────── */

/* A ring, shared by the two ends, and a count of how many ends are still
 * open — which is what makes a read return end-of-file rather than blocking
 * for ever once the writer has gone, and what makes a write fail rather than
 * filling a buffer nobody will drain.
 *
 * 4 KiB because that is the capacity a program may assume; it is also what
 * makes a report from a failed `exec` fit in one write. */
#define PIPE_BYTES 4096u

struct pipe {
    uint8_t data[PIPE_BYTES];
    uint32_t head;
    uint32_t count;
    bool reader_open;
    bool writer_open;
    /* Both ends, so a change at one is announced at the **other**: a
     * reader waits edge-triggered on the read end (Go's poller does), so a
     * write that only marked the write end changed never woke it, and nor
     * did the writer closing — a child's output, and its end of file,
     * never reached the parent. NULL once that end is released. */
    struct file *reader;
    struct file *writer;
};

/* Tells whoever waits on the other end that this end did something. */
static void announce(struct file *other) {
    if (other != NULL) {
        file_readiness_changed(other);
    }
    (void)sched_futex_wake(SCHED_POLLER_KEY, 64u);
}

static uint32_t pipe_used(const struct pipe *pp) {
    return pp->count;
}

static int32_t pipe_read(struct file *f, void *buf, uint32_t n) {
    struct pipe *pp = f->priv;
    uint8_t *to = buf;
    uint32_t took = 0, first;
    if (pipe_used(pp) == 0) {
        /* **End of file only when the writer has gone.** An empty pipe with
         * a live writer is "not yet", which is `EAGAIN` — reporting 0 there
         * would tell the reader the conversation was over. */
        return pp->writer_open ? KERR_AGAIN : 0;
    }
    took = n < pp->count ? n : pp->count;
    first = took < PIPE_BYTES - pp->head ? took : PIPE_BYTES - pp->head;
    memcpy(to, pp->data + pp->head, first); /* two runs, not a byte at a time: to the ring's end, then its start */
    memcpy(to + first, pp->data, took - first);
    pp->head = (pp->head + took) % PIPE_BYTES;
    pp->count -= took;
    file_readiness_changed(f);
    announce(pp->writer); /* room to write again */
    return (int32_t)took;
}

static int32_t pipe_write(struct file *f, const void *buf, uint32_t n) {
    struct pipe *pp = f->priv;
    const uint8_t *from = buf;
    uint32_t put = 0, at, first;
    if (!pp->reader_open) {
        /* Writing to a pipe nobody will read. Linux also raises SIGPIPE;
         * the error alone is what a runtime checks. */
        return KERR_PIPE;
    }
    put = n < PIPE_BYTES - pp->count ? n : PIPE_BYTES - pp->count;
    at = (pp->head + pp->count) % PIPE_BYTES;
    first = put < PIPE_BYTES - at ? put : PIPE_BYTES - at;
    memcpy(pp->data + at, from, first);
    memcpy(pp->data, from + first, put - first);
    pp->count += put;
    if (put == 0) {
        return KERR_AGAIN; /* full: a short write of zero is a would-block */
    }
    file_readiness_changed(f);
    announce(pp->reader); /* something to read */
    return (int32_t)put;
}

static uint32_t pipe_read_poll(struct file *f) {
    const struct pipe *pp = f->priv;
    uint32_t ready = pipe_used(pp) != 0 ? EPOLLIN : 0u;
    /* A closed writer makes the end readable *and* hung up: a reader must
     * wake to see the end of the stream, not wait for data that cannot
     * come. */
    return ready | (pp->writer_open ? 0u : (EPOLLIN | EPOLLHUP));
}

static uint32_t pipe_write_poll(struct file *f) {
    const struct pipe *pp = f->priv;
    uint32_t ready = pipe_used(pp) < PIPE_BYTES ? EPOLLOUT : 0u;
    return ready | (pp->reader_open ? 0u : EPOLLERR);
}

/* The ring is freed when **both** ends have gone, which is why each end's
 * release only clears its own flag. */
static void pipe_release_read(struct file *f) {
    struct pipe *pp = f->priv;
    pp->reader_open = false;
    pp->reader = NULL;
    announce(pp->writer); /* a writer now gets EPIPE */
    if (!pp->writer_open) {
        kfree(pp);
    }
}

static void pipe_release_write(struct file *f) {
    struct pipe *pp = f->priv;
    pp->writer_open = false;
    pp->writer = NULL;
    announce(pp->reader); /* the reader now sees end of file */
    if (!pp->reader_open) {
        kfree(pp);
    }
}

/* `FIONREAD`: what a read would take now. */
static int32_t pipe_ioctl(struct file *f, uint32_t request, virt_t arg) {
    int32_t n = (int32_t)pipe_used(f->priv);
    if (request != FIONREAD_REQ) {
        return KERR_NOTTY;
    }
    return uspace_copy_out(arg, &n, sizeof n) == KERR_OK ? KERR_OK : KERR_FAULT;
}

static const struct file_ops pipe_read_ops = {
    .kind = "pipe:",
    .ioctl = pipe_ioctl,
    .read = pipe_read,
    .poll = pipe_read_poll,
    .release = pipe_release_read,
};

static const struct file_ops pipe_write_ops = {
    .kind = "pipe:",
    .write = pipe_write,
    .poll = pipe_write_poll,
    .release = pipe_release_write,
};

/* Both ends of a new pipe into the descriptor table, or neither. */
static int install_both_ends(int32_t out[2], struct file *r, struct file *w) {
    out[0] = (int32_t)fd_install(r);
    out[1] = (int32_t)fd_install(w);
    if (out[0] < 0 || out[1] < 0) {
        (void)fd_close(out[0]);
        (void)fd_close(out[1]);
        return KERR_MFILE;
    }
    return KERR_OK;
}

int fdobjects_open_pipe(int32_t out[2], uint32_t flags) {
    struct pipe *pp = kzalloc(sizeof *pp);
    struct file *r;
    struct file *w;
    if (pp == NULL) {
        return KERR_NOMEM;
    }
    pp->reader_open = true;
    pp->writer_open = true;
    r = file_new(&pipe_read_ops, pp, flags);
    w = file_new(&pipe_write_ops, pp, flags);
    if (r == NULL || w == NULL) {
        file_put(r);
        file_put(w);
        kfree(pp);
        return KERR_NOMEM;
    }
    pp->reader = r;
    pp->writer = w;
    w->serial = r->serial; /* one pipe, seen from both ends */
    return install_both_ends(out, r, w);
}

/* ── the epoll instance ─────────────────────────────────────────────────── */

/* **One watch per descriptor a process can have** (`FD_MAX`), because a Go
 * program has one epoll instance for all of them. It was 32: sshd serving a
 * dozen logins (a socket and pipes each) ran out, `epoll_ctl(ADD)` answered
 * ENOSPC, Go reported it as an accept error, and sshd exited — every login
 * in flight dropped with it (2026-12-16, test/hil/stress.py). Scans stop at
 * the instance's high-water mark (`top`), so a small program pays for the
 * watches it used, not for 256. */
#define EPOLL_WATCHED FD_MAX

struct epoll_watch {
    int32_t fd;
    bool used;
    uint32_t events; /* what the caller is interested in */
    uint64_t data;   /* the caller's token, returned unchanged */
    /* Edge-triggered (`EPOLLET`) only: the file's readiness generation when
     * this watch was last reported, and the readiness last seen. */
    uint32_t reported_gen;
    uint32_t seen;
    bool reported;
};

struct epoll {
    uint32_t top; /* one past the highest slot ever used: where scans stop */
    struct epoll_watch watch[EPOLL_WATCHED];
};

static void epoll_release(struct file *f) {
    kfree(f->priv);
}

/* An epoll instance is itself pollable — a program may put one inside
 * another — and it is readable when anything it watches is ready. */
static uint32_t epoll_poll(struct file *f) {
    const struct epoll *ep = f->priv;
    for (uint32_t i = 0; i < ep->top; i++) {
        struct file *watched;
        if (!ep->watch[i].used) {
            continue;
        }
        watched = fd_get(ep->watch[i].fd);
        pollwait_met(watched); /* who waits for this instance waits for what it watches */
        if (watched != NULL && (file_poll(watched) & ep->watch[i].events) != 0) {
            return EPOLLIN;
        }
    }
    return 0;
}

static const struct file_ops epoll_ops = {
    .kind = "anon_inode:[eventpoll]",
    .poll = epoll_poll,
    .release = epoll_release,
};

int fdobjects_open_epoll(uint32_t flags) {
    struct epoll *ep = kzalloc(sizeof *ep);
    struct file *f;
    if (ep == NULL) {
        return KERR_NOMEM;
    }
    f = file_new(&epoll_ops, ep, flags);
    if (f == NULL) {
        kfree(ep);
        return KERR_NOMEM;
    }
    return fd_install(f);
}

/* The instance a descriptor names, or NULL when it is not one. */
static struct epoll *epoll_of(int32_t epfd) {
    struct file *f = fd_use(epfd);
    return f != NULL && f->ops == &epoll_ops ? f->priv : NULL;
}

static struct epoll_watch *find_watch(struct epoll *ep, int32_t fd) {
    for (uint32_t i = 0; i < ep->top; i++) {
        if (ep->watch[i].used && ep->watch[i].fd == fd) {
            return &ep->watch[i];
        }
    }
    return NULL;
}

int fdobjects_epoll_ctl(int32_t epfd, int32_t op, int32_t fd,
                        const struct user_epoll_event *event) {
    struct epoll *ep = epoll_of(epfd);
    struct epoll_watch *w;
    if (ep == NULL) {
        return KERR_BADF;
    }
    if (fd_get(fd) == NULL) {
        return KERR_BADF;
    }
    w = find_watch(ep, fd);
    switch (op) {
    case EPOLL_CTL_DEL:
        if (w == NULL) {
            return KERR_NOENT;
        }
        w->used = false;
        return KERR_OK;
    case EPOLL_CTL_MOD:
        if (w == NULL) {
            return KERR_NOENT;
        }
        break;
    case EPOLL_CTL_ADD:
        if (w != NULL) {
            return KERR_EXIST;
        }
        for (uint32_t i = 0; i < EPOLL_WATCHED && w == NULL; i++) {
            w = ep->watch[i].used ? NULL : &ep->watch[i];
        }
        if (w == NULL) {
            return KERR_NOSPC;
        }
        if ((uint32_t)(w - ep->watch) >= ep->top) {
            ep->top = (uint32_t)(w - ep->watch) + 1u;
        }
        break;
    default:
        return KERR_INVAL;
    }
    if (event == NULL) {
        return KERR_FAULT;
    }
    /* **`EPOLLERR` and `EPOLLHUP` are always reported**, whether or not they
     * were asked for — that is the interface's rule, and a runtime relies on
     * it to notice a connection that failed rather than one that became
     * readable. */
    *w = (struct epoll_watch){.fd = fd,
                              .used = true,
                              .events = event->events | EPOLLERR | EPOLLHUP,
                              .data = event->data};
    return KERR_OK;
}

/* Whether a watch is reported now. Level-triggered: whenever it is ready.
 * Edge-triggered (`EPOLLET`, which Go's runtime asks for on every
 * descriptor): only once per change — the file's readiness generation has
 * moved since this watch was last reported, or a bit is set that was clear
 * the last time anybody looked (for the console, which has no generation).
 * Without this a descriptor that simply stays writable was reported on every
 * call, and an idle Go program's poller spun at 23,000 `epoll_pwait`s a
 * second. The readiness is noted even when nothing is ready, so that a rise
 * after a fall is an edge. */
static bool is_reported(struct epoll_watch *w, const struct file *f, uint32_t ready) {
    bool edge;
    if ((w->events & EPOLLET) == 0) {
        return ready != 0;
    }
    edge = ready != 0 &&
           (!w->reported || f->poll_gen != w->reported_gen || (ready & ~w->seen) != 0);
    w->seen = ready;
    if (edge) {
        w->reported = true;
        w->reported_gen = f->poll_gen;
    }
    return edge;
}

int fdobjects_epoll_collect(int32_t epfd, struct user_epoll_event *out, uint32_t max) {
    struct epoll *ep = epoll_of(epfd);
    uint32_t found = 0;
    if (ep == NULL) {
        return KERR_BADF;
    }
    for (uint32_t i = 0; i < ep->top && found < max; i++) {
        struct file *watched;
        uint32_t ready;
        if (!ep->watch[i].used) {
            continue;
        }
        watched = fd_get(ep->watch[i].fd);
        if (watched == NULL) {
            /* The descriptor was closed without being removed, which is a
             * program's mistake rather than a kernel's: drop the watch
             * rather than report on a file that is gone. */
            ep->watch[i].used = false;
            continue;
        }
        pollwait_met(watched);
        ready = file_poll(watched) & ep->watch[i].events;
        if (is_reported(&ep->watch[i], watched, ready)) {
            out[found].events = ready;
            out[found].padding = 0;
            out[found].data = ep->watch[i].data;
            found++;
        }
    }
    return (int)found;
}

/* ── seeking ──────────────────────────────────────────────────────────────
 *
 * **Why this is one function rather than an op on every object.** Only two
 * kinds of descriptor here have a position at all — a file opened for
 * reading, which holds its contents and an offset into them, and one opened
 * for writing, which remembers where the next byte goes. Everything else is
 * a stream: a console, a pipe, a socket, an eventfd. `lseek` on a stream is
 * `ESPIPE`, which is what a program checks for to find out whether it may
 * seek at all — so answering it correctly matters as much as seeking does.
 */
/* A write descriptor's file as it is on disk: its end is its size there,
 * not how far this descriptor has written — another descriptor, or a
 * truncate, may have moved it. */
static uint64_t written_size(int32_t fd) {
    const char *path = fdobjects_path_of(fd);
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    return path != NULL && xfsmount_stat_full(path, &mode, &size, &nlink) == KERR_OK ? size : 0;
}

/* Where a seek on `f` starts from and how long its object is, for the
 * kinds of descriptor that have a position: a file being read, one being
 * written, a directory, and a positional device. `ESPIPE` for the rest. */
static int seek_span(const struct file *f, int32_t fd, uint64_t *at, uint64_t *size) {
    if (f->ops == &diskfile_ops) {
        const struct diskfile *d = f->priv;
        *at = d->offset;
        *size = diskfile_size(d);
    } else if (f->ops == &writefile_ops) {
        *at = ((const struct writefile *)f->priv)->offset;
        *size = written_size(fd);
    } else if (f->ops == &dirfile_ops) {
        /* Counted in entries, as each record's `d_off` is: `rewinddir` and
         * `seekdir`. No program can know where it ends. */
        *at = ((const struct dirfile *)f->priv)->handed_over;
        *size = INT64_MAX;
    } else if (f->ops->pread != NULL && f->ops->size != NULL) {
        *at = f->pos;
        *size = f->ops->size((struct file *)f);
    } else {
        return KERR_SPIPE;
    }
    return KERR_OK;
}

/* Moves `f`'s position to `at`, wherever that kind keeps it. */
static void seek_store(struct file *f, uint64_t at) {
    if (f->ops == &diskfile_ops) {
        ((struct diskfile *)f->priv)->offset = at;
    } else if (f->ops == &writefile_ops) {
        ((struct writefile *)f->priv)->offset = at;
    } else if (f->ops == &dirfile_ops) {
        ((struct dirfile *)f->priv)->handed_over = (uint32_t)at;
    } else {
        f->pos = at;
    }
}

/* Where `whence` measures from: the start, `here`, or the end (`size`).
 * KERR_INVAL for any other. */
static int seek_origin(uint32_t whence, uint64_t here, uint64_t size, uint64_t *origin) {
    switch (whence) {
    case SEEK_SET:
        *origin = 0;
        return KERR_OK;
    case SEEK_CUR:
        *origin = here;
        return KERR_OK;
    case SEEK_END:
        *origin = size;
        return KERR_OK;
    default:
        return KERR_INVAL;
    }
}

int fdobjects_seek(int32_t fd, int64_t offset, uint32_t whence, uint64_t *result) {
    /* **The descriptor itself, not `fdobjects_file_of`**, which answers for
     * read descriptors only: every `lseek` on a file opened for writing was
     * `EBADF`, and the write branch below was never reached. */
    struct file *f = fd_use(fd);
    uint64_t base = 0;
    uint64_t size = 0;
    int rc = f != NULL ? seek_span(f, fd, &base, &size) : KERR_BADF;
    rc = rc != KERR_OK ? rc : seek_origin(whence, base, size, &base);
    if (rc != KERR_OK) {
        return rc;
    }
    /* **A negative result is refused, not clamped.** Clamping to zero would
     * let a program that computed an offset wrongly carry on reading from
     * the start of the file and get plausible data from the wrong place. */
    if (offset < 0 && (uint64_t)(-offset) > base) {
        return KERR_INVAL;
    }
    base = offset < 0 ? base - (uint64_t)(-offset) : base + (uint64_t)offset;
    seek_store(f, base);
    *result = base;
    return KERR_OK;
}

/* The path a descriptor was opened from, when it remembers one.
 *
 * **Only a descriptor opened for writing does.** One opened for reading
 * holds the file's bytes rather than its name, which is what makes reads
 * cheap and what makes this return NULL for them. That is a real limit and
 * `ftruncate` names it: a read-only descriptor cannot be truncated here,
 * and a file unlinked while open cannot be truncated by name because the
 * name is gone.
 *
 * The path is assembled into a static buffer because the two halves are
 * stored separately and there is nowhere else to join them. One buffer is
 * enough: the caller uses it immediately and the kernel lock is held across
 * the syscall, so a second call cannot be in flight.
 */
static struct writefile *writefile_of(int32_t fd) {
    struct file *f = fd_use(fd);
    return f != NULL && f->ops == &writefile_ops ? f->priv : NULL;
}

int fdobjects_identity_of(int32_t fd, uint64_t *identity) {
    const struct writefile *w = writefile_of(fd);
    if (w == NULL) {
        return KERR_BADF;
    }
    *identity = w->identity;
    return KERR_OK;
}

int fdobjects_file_identity_of(int32_t fd, uint64_t *identity) {
    const struct writefile *w = writefile_of(fd);
    struct file *f = fd_use(fd);
    if (w != NULL) {
        *identity = w->identity;
        return KERR_OK;
    }
    if (f == NULL || f->ops != &diskfile_ops) {
        return KERR_BADF;
    }
    *identity = ((const struct diskfile *)f->priv)->identity;
    return KERR_OK;
}

int fdobjects_stat_of(int32_t fd, uint32_t *mode, uint64_t *size, uint32_t *nlink,
                      uint64_t *ino) {
    const struct writefile *w = writefile_of(fd);
    struct file *f = fd_use(fd);
    if (w == NULL && f != NULL && f->ops == &diskfile_ops) {
        const struct diskfile *d = f->priv;
        *ino = d->identity;
        return xfsmount_stat_full(d->path, mode, size, nlink); /* never loads the file */
    }
    if (w == NULL) {
        return KERR_BADF;
    }
    *ino = w->identity;
    return xfsmount_stat_full(w->path, mode, size, nlink);
}

int fdobjects_expect_size(int32_t fd, uint64_t bytes) {
    struct file *f = fd_use(fd);
    if (f == NULL || f->ops != &writefile_ops) {
        return f == NULL ? KERR_BADF : KERR_NOTSUP;
    }
    return xfsmount_expect_size(((const struct writefile *)f->priv)->path, bytes);
}

int fdobjects_sync(int32_t fd) {
    struct file *f = fd_use(fd);
    if (f == NULL) {
        return KERR_BADF;
    }
    if (f->ops == &writefile_ops) {
        const struct writefile *w = f->priv;
        int rc = w->pages != NULL ? filepages_sync(w->pages) : xfsmount_sync_path(w->path);
        return rc != KERR_OK ? rc : xfsmount_sync_mounted(); /* a FAT that flushes later: now */
    }
    if (f->ops == &dirfile_ops) {
        return xfsmount_sync_path(((const struct dirfile *)f->priv)->path);
    }
    return f->ops == &diskfile_ops ? xfsmount_flush() : KERR_INVAL;
}

const char *fdobjects_path_of(int32_t fd) {
    static char joined[WRITEFILE_PATH_MAX * 2u];
    struct file *f = fd_use(fd); /* a write descriptor: `fdobjects_file_of` never returns one */
    const struct writefile *w;
    uint32_t at = 0;
    if (f == NULL || f->ops != &writefile_ops) {
        return NULL;
    }
    w = f->priv;
    while (w->dir[at] != '\0' && at + 2u < sizeof joined) {
        joined[at] = w->dir[at];
        at++;
    }
    if (at > 0 && joined[at - 1u] != '/') {
        joined[at++] = '/';
    }
    for (uint32_t i = 0; w->leaf[i] != '\0' && at + 1u < sizeof joined; i++) {
        joined[at++] = w->leaf[i];
    }
    joined[at] = '\0';
    return joined;
}

/* Whether `path` is `at` or lies beneath it. */
static bool under_mount(const char *path, const char *at) {
    uint32_t i = 0;
    while (at[i] != '\0') {
        if (path[i] != at[i]) {
            return false;
        }
        i++;
    }
    return path[i] == '\0' || path[i] == '/';
}

/* Whether any descriptor holds a file or directory under mount point `at`:
 * what makes umount2 answer EBUSY. */
bool fdobjects_open_under(const char *at) {
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if ((writefiles[i].used && under_mount(writefiles[i].path, at)) ||
            (dirfiles[i].used && under_mount(dirfiles[i].path, at)) ||
            (diskfiles[i].used && under_mount(diskfiles[i].path, at))) {
            return true;
        }
    }
    return false;
}

/* The path any file descriptor was opened from — a file being read or
 * written, or a directory — for `fchmod`; NULL for anything else. */
struct pagecache_file *fdobjects_pages_of(int32_t fd) {
    const struct file *f = fd_get(fd);
    if (f != NULL && f->ops == &writefile_ops) {
        return ((const struct writefile *)f->priv)->pages;
    }
    return f != NULL && f->ops == &diskfile_ops ? diskfile_pages(f->priv) : NULL;
}

int fdobjects_truncate(int32_t fd, uint64_t size) {
    const struct file *f = fd_get(fd);
    const struct writefile *w = f != NULL && f->ops == &writefile_ops ? f->priv : NULL;
    return w != NULL && w->pages != NULL ? filepages_truncate(w->pages, size) : KERR_NOTSUP;
}

const char *fdobjects_file_path(int32_t fd) {
    struct file *f = fd_use(fd);
    if (f == NULL) {
        return NULL;
    }
    if (f->ops == &diskfile_ops) {
        return ((const struct diskfile *)f->priv)->path;
    }
    if (f->ops == &dirfile_ops) {
        return ((const struct dirfile *)f->priv)->path;
    }
    return f->ops == &writefile_ops ? ((const struct writefile *)f->priv)->path : NULL;
}

bool fdobjects_snapshot_len(int32_t fd, uint64_t *len, bool *writable_by_owner) {
    struct file *f = fd_use(fd);
    if (f == NULL || (f->ops != &procfile_ops && f->ops != &comm_ops && f->ops != &resolv_ops &&
                      f->ops != &proc_write_ops)) {
        return false;
    }
    *len = ((const struct snapshot *)f->priv)->len;
    *writable_by_owner = f->ops == &resolv_ops || f->ops == &comm_ops;
    return true;
}
