/* Descriptors and what moves through them: `read`, `write` and their
 * vectored and positioned forms, `fcntl`, `dup`, `close`, `pipe2`
 * (plan B2.6). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "kernel/kcost.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/fdobjects.h"
#include "kernel/file.h"
#include "kernel/flock.h"
#include "kernel/memfd.h"
#include "kernel/sched.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"

/* The most one piece of a transfer moves; a short count is an answer every
 * caller has to take. */
#define IO_MAX (1u << 20)

struct user_iovec {
    uint64_t base;
    uint64_t len;
};

static uint32_t clamped(uint64_t n) {
    return n > IO_MAX ? IO_MAX : (uint32_t)n;
}

/* ── what a descriptor may do ───────────────────────────────────────────── */

/* The access mode a descriptor was opened with. One opened by a path says
 * so; a pipe's end, a socket or the console is what its operations are. */
static uint32_t access_mode(const struct file *f) {
    if (f->path != NULL) {
        return f->flags & O_ACCMODE;
    }
    if (f->ops->read != NULL && f->ops->write != NULL) {
        return O_RDWR;
    }
    return f->ops->write != NULL ? O_WRONLY : O_RDONLY;
}

/* Whether f takes reads (or writes): `EBADF` otherwise, and for an O_PATH
 * descriptor, which only names a place. */
static bool takes(const struct file *f, bool writing) {
    if (f == NULL || (f->flags & O_PATH) != 0) {
        return false;
    }
    return writing ? f->ops->write != NULL && access_mode(f) != O_RDONLY
                   : f->ops->read != NULL && access_mode(f) != O_WRONLY;
}

/* ── reading and writing ────────────────────────────────────────────────── */

/* How often a blocked read looks again, whatever woke it or did not.
 *
 * A blocking read waits **as long as Linux's does**: until there is
 * something, the far end goes, or a signal arrives (EINTR). It gave up after
 * 30 s with EAGAIN, on the reasoning that no program reads that long on
 * purpose — but a login shell waiting for its next command does exactly
 * that, and Go takes EAGAIN on a blocking descriptor as an error: every idle
 * SSH session ended after 30 s (2026-12-15). Each wait is still bounded, so
 * no wake is relied on. */
#define READ_RECHECK_NS 20000000ull

/* After an object answered "would block" (`KERR_AGAIN`): a non-blocking
 * descriptor gets the EAGAIN, a pending signal ends the wait as EINTR, and a
 * blocking one waits for the object's readiness (the poller key every object
 * wakes) and returns 0 so the caller tries again. One rule for reads and
 * writes: a blocking descriptor blocks, in both directions. */
static int64_t wait_until_ready(const struct file *f) {
    if ((f->flags & O_NONBLOCK) != 0) {
        return KERR_AGAIN;
    }
    if (sched_signal_pending()) {
        return KERR_INTR;
    }
    (void)sched_futex_wait(SCHED_POLLER_KEY, timer_ns() + READ_RECHECK_NS);
    return 0;
}

/* One read of an object, waiting while it has nothing if the descriptor
 * blocks.
 *
 * **A blocking descriptor blocks.** It did not: every object here
 * answers `EAGAIN` when it has nothing, which is right for a
 * non-blocking caller and was being handed to blocking ones too.
 *
 * Go hid that for sockets — its netpoller sets `O_NONBLOCK` and waits in
 * epoll — but `os/exec` reads the child's status pipe with a *blocking*
 * read, and a child that succeeds writes nothing at all. So the parent
 * got `EAGAIN`, and Go reads a failed read of that pipe as **the child
 * having failed**: every `exec` reported `fork/exec: resource
 * temporarily unavailable` while nothing on the exec path had refused
 * anything. Four boots went into clone, execve, the process table and
 * the thread table before the dispatcher was asked which syscall
 * answered `EAGAIN` and said `read`.
 *
 * The wait is on the poller key, which is what every object already
 * wakes when its readiness changes. */
static int64_t read_blocking(struct file *f, void *to, uint32_t n) {
    for (;;) {
        int64_t got = f->ops->read(f, to, n);
        int64_t waited;
        if (got != KERR_AGAIN) {
            return got;
        }
        if ((waited = wait_until_ready(f)) != 0) {
            return waited;
        }
    }
}

/* One write to an object, waiting while it is full if the descriptor blocks.
 *
 * **A blocking writer was handed the would-block.** `sys_read` had learned to
 * wait (2026-12-15) and writes never had: a full pipe answers `KERR_AGAIN`, so
 * the 4 KiB pipe between `cat file` and `wc` filled and `cat` failed with
 * "resource temporarily unavailable" at 8 KiB, and a command's output over SSH
 * (a pipe to sshd) stopped at 4 KiB, while SFTP, which writes a socket Go
 * polls, was whole (2026-12-16). A partial write is returned as it is; the
 * caller writes the rest, as with Linux. */
static int64_t write_blocking(struct file *f, const void *from, uint32_t n) {
    for (;;) {
        int64_t put = f->ops->write(f, from, n);
        int64_t waited;
        if (put != KERR_AGAIN) {
            return put;
        }
        if ((waited = wait_until_ready(f)) != 0) {
            return waited;
        }
    }
}

/* One transfer as a program asked for it: which way, and where — at a
 * position of its own (`pread`), or at the descriptor's. */
struct transfer {
    struct file *f;
    bool writing;
    bool placed;
    uint64_t at;
};

/* Moves one piece. Only the first waits: once some bytes have moved, an
 * object that would block ends the call with that count. */
static int64_t move_piece(const struct transfer *t, virt_t base, uint32_t n, bool first) {
    void *buf = (void *)(uintptr_t)base;
    if (t->placed) {
        return t->writing ? t->f->ops->pwrite(t->f, buf, n, t->at)
                          : t->f->ops->pread(t->f, buf, n, t->at);
    }
    if (!(t->writing ? uspace_can_read(base, n) : uspace_can_write(base, n))) {
        return KERR_FAULT;
    }
    if (!first) {
        return t->writing ? t->f->ops->write(t->f, buf, n) : t->f->ops->read(t->f, buf, n);
    }
    return t->writing ? write_blocking(t->f, buf, n) : read_blocking(t->f, buf, n);
}

/* Whether a transfer can be made at all: the descriptor's mode, and for a
 * placed one an object that has positions (`ESPIPE`) and a place in it. */
static int transfer_refused(const struct transfer *t) {
    if (!takes(t->f, t->writing)) {
        return KERR_BADF;
    }
    if (!t->placed) {
        return KERR_OK;
    }
    if (t->writing ? t->f->ops->pwrite == NULL : t->f->ops->pread == NULL) {
        return KERR_SPIPE;
    }
    return (int64_t)t->at < 0 ? KERR_INVAL : KERR_OK;
}

/* `read` and `write`.
 *
 * **A write of nothing writes nothing, successfully**, as on Linux. The
 * objects answer "moved nothing" as a would-block (a full pipe), so a
 * zero-length write reached them as EAGAIN, and Go's bufio.Writer.Flush of
 * an empty line end, or `head` at the end of its input, failed with
 * "resource temporarily unavailable" (2026-12-15). */
static int64_t whole(struct trapframe *tf, bool writing, bool placed) {
    struct transfer t = {fd_use((int32_t)sysarg(tf, 0)), writing, placed,
                         placed ? sysarg(tf, 3) : 0};
    uint32_t n = clamped(sysarg(tf, 2));
    int rc = transfer_refused(&t);
    if (rc != KERR_OK || n == 0) {
        return rc; /* nothing asked for: nothing moved, and nothing waited for (a read of no bytes from an empty
                    * pipe slept until somebody wrote: tests/userland/copyalign, 2027-01-02) */
    }
    return move_piece(&t, sysarg(tf, 1), n, true);
}

static int64_t sys_read(struct trapframe *tf) {
    return whole(tf, false, false);
}

static int64_t sys_write(struct trapframe *tf) {
    return whole(tf, true, false);
}

/* `pread64` and `pwrite64`: a transfer at a position, leaving the
 * descriptor's own offset alone — how SQLite reads and writes every page of
 * a database. The buffer is checked by the copy that uses it. */
static int64_t sys_pread64(struct trapframe *tf) {
    return KCOST(KCOST_PREAD, whole(tf, false, true));
}

static int64_t sys_pwrite64(struct trapframe *tf) {
    return whole(tf, true, true);
}

#define IOV_MAX 1024u

/* The scattered forms, which every runtime prints with. Each piece's address
 * is copied in as it is reached, never read in place: a sleep in one piece
 * lets another thread rewrite the list. Stops at a short piece, which is the
 * end of the file or an object that is full. */
static int64_t scattered(struct transfer *t, virt_t iov, uint64_t count) {
    int64_t total = 0;
    int rc = count > IOV_MAX ? KERR_INVAL : transfer_refused(t);
    for (uint64_t i = 0; rc == KERR_OK && i < count; i++) {
        struct user_iovec v;
        int64_t moved;
        if (uspace_copy_in(&v, iov + i * sizeof v, sizeof v) != KERR_OK) {
            return total > 0 ? total : KERR_FAULT;
        }
        if (v.len == 0) {
            continue;
        }
        moved = move_piece(t, v.base, clamped(v.len), total == 0);
        if (moved < 0) {
            return total > 0 ? total : moved;
        }
        total += moved;
        t->at += (uint64_t)moved;
        if ((uint64_t)moved < v.len) {
            break;
        }
    }
    return rc != KERR_OK ? rc : total;
}

static int64_t sys_readv(struct trapframe *tf) {
    struct transfer t = {fd_use((int32_t)sysarg(tf, 0)), false, false, 0};
    return scattered(&t, sysarg(tf, 1), sysarg(tf, 2));
}

static int64_t sys_writev(struct trapframe *tf) {
    struct transfer t = {fd_use((int32_t)sysarg(tf, 0)), true, false, 0};
    return scattered(&t, sysarg(tf, 1), sysarg(tf, 2));
}

static int64_t sys_preadv(struct trapframe *tf) {
    struct transfer t = {fd_use((int32_t)sysarg(tf, 0)), false, true, sysarg(tf, 3)};
    return scattered(&t, sysarg(tf, 1), sysarg(tf, 2));
}

static int64_t sys_pwritev(struct trapframe *tf) {
    struct transfer t = {fd_use((int32_t)sysarg(tf, 0)), true, true, sysarg(tf, 3)};
    return scattered(&t, sysarg(tf, 1), sysarg(tf, 2));
}

/* `preadv2` and `pwritev2`'s flags this kernel can answer for: RWF_HIPRI is
 * a hint, and RWF_NOAPPEND asks for what a placed write does here anyway
 * (musl's `pwrite` passes it). The rest would be promises not kept. */
#define RWF_HIPRI 0x01u
#define RWF_NOAPPEND 0x20u

/* The second forms: offset -1 means the descriptor's own position. */
static int64_t scattered2(struct trapframe *tf, bool writing) {
    uint64_t at = sysarg(tf, 3);
    struct transfer t = {fd_use((int32_t)sysarg(tf, 0)), writing, at != (uint64_t)-1, at};
    if ((sysarg(tf, 5) & ~(uint64_t)(RWF_HIPRI | RWF_NOAPPEND)) != 0) {
        return KERR_NOTSUP;
    }
    return scattered(&t, sysarg(tf, 1), sysarg(tf, 2));
}

static int64_t sys_preadv2(struct trapframe *tf) {
    return scattered2(tf, false);
}

static int64_t sys_pwritev2(struct trapframe *tf) {
    return scattered2(tf, true);
}

/* ── the descriptors themselves ─────────────────────────────────────────── */

/* A runtime **checks descriptors 0, 1 and 2 before it does anything else** —
 * `runtime.checkfds` asks `fcntl(F_GETFD)` of each — and anything other than
 * success or EBADF makes it abort with "cannot open standard fds" before
 * `main` is reached. That was the first thing a real Go binary did here. */
#define F_DUPFD 0u
#define F_GETFD 1u
#define F_SETFD 2u
#define F_GETFL 3u
#define F_SETFL 4u
#define F_DUPFD_CLOEXEC 1030u
#define FD_CLOEXEC_BIT 1u

/* The status flags `fcntl` may change and report, the access mode aside. */
#define STATUS_FLAGS (O_NONBLOCK | O_APPEND)

/* A copy at the lowest free descriptor from `min` up. */
static int64_t dup_from(int32_t fd, uint64_t min, bool cloexec) {
    int copy = fd_dup_from(fd, min);
    if (copy >= 0 && cloexec) {
        fd_set_cloexec(copy, true);
    }
    return copy;
}

static int64_t sys_fcntl(struct trapframe *tf) {
    int32_t fd = (int32_t)sysarg(tf, 0);
    uint64_t arg = sysarg(tf, 2);
    struct file *f = fd_use(fd);
    if (f == NULL) {
        return KERR_BADF;
    }
    switch (sysarg(tf, 1)) {
    case F_DUPFD:
    case F_DUPFD_CLOEXEC:
        return dup_from(fd, arg, sysarg(tf, 1) == F_DUPFD_CLOEXEC);
    case F_GETFD:
        return fd_cloexec(fd) ? FD_CLOEXEC_BIT : 0;
    case F_SETFD:
        fd_set_cloexec(fd, (arg & FD_CLOEXEC_BIT) != 0);
        return 0;
    case F_GETFL:
        return (int64_t)((f->flags & (STATUS_FLAGS | O_PATH)) | access_mode(f));
    case F_SETFL:
        f->flags = (f->flags & ~STATUS_FLAGS) | ((uint32_t)arg & STATUS_FLAGS);
        return 0;
    case F_ADD_SEALS:
        return memfd_add_seals(f, arg);
    case F_GET_SEALS:
        return memfd_get_seals(f);
    default:
        /* Record locks (kernel/flock.c); anything else is unknown. */
        return flock_handles(sysarg(tf, 1)) ? flock_fcntl(fd, (uint32_t)sysarg(tf, 1), arg)
                                            : KERR_INVAL;
    }
}

static int64_t sys_flock(struct trapframe *tf) {
    return flock_whole((int32_t)sysarg(tf, 0), (uint32_t)sysarg(tf, 1));
}

static int64_t sys_close(struct trapframe *tf) {
    flock_closing((int32_t)sysarg(tf, 0)); /* POSIX: any close drops the file's locks */
    return KCOST(KCOST_CLOSE, fd_close((int32_t)sysarg(tf, 0)));
}

static int64_t sys_dup(struct trapframe *tf) {
    return fd_dup((int32_t)sysarg(tf, 0));
}

/* `dup3`: duplicate onto a chosen descriptor. This is what puts a pipe on
 * descriptor 1 before an `exec`, and the reason the call exists. Unlike
 * `dup2` it refuses `from == to`, which is how a caller can tell the two
 * apart. */
static int64_t sys_dup3(struct trapframe *tf) {
    int32_t from = (int32_t)sysarg(tf, 0), to = (int32_t)sysarg(tf, 1);
    uint64_t flags = sysarg(tf, 2);
    int rc;
    if (from == to || (flags & ~(uint64_t)O_CLOEXEC) != 0) {
        return KERR_INVAL;
    }
    rc = fd_dup_to(from, to);
    if (rc >= 0 && (flags & O_CLOEXEC) != 0) {
        fd_set_cloexec(to, true);
    }
    return rc;
}

static int64_t sys_pipe2(struct trapframe *tf) {
    int32_t fds[2] = {-1, -1};
    uint64_t flags = sysarg(tf, 1);
    int rc = (flags & ~(uint64_t)(O_NONBLOCK | O_CLOEXEC)) != 0
                 ? KERR_INVAL
                 : fdobjects_open_pipe(fds, (uint32_t)flags);
    if (rc != KERR_OK) {
        return rc;
    }
    if (uspace_copy_out(sysarg(tf, 0), fds, sizeof fds) != KERR_OK) {
        (void)fd_close(fds[0]);
        (void)fd_close(fds[1]);
        return KERR_FAULT;
    }
    return 0;
}

const struct syscall_entry sys_io_table[] = {
    {SYS_FCNTL, "fcntl", sys_fcntl},
    {SYS_FLOCK, "flock", sys_flock},
    {SYS_READ, "read", sys_read},
    {SYS_PREAD64, "pread64", sys_pread64},
    {68u, "pwrite64", sys_pwrite64},
    {SYS_WRITE, "write", sys_write},
    {SYS_WRITEV, "writev", sys_writev},
    {SYS_CLOSE, "close", sys_close},
    {SYS_DUP, "dup", sys_dup},
    {SYS_DUP3, "dup3", sys_dup3},
    {SYS_PIPE2, "pipe2", sys_pipe2},
    {65u, "readv", sys_readv},
    {69u, "preadv", sys_preadv},
    {70u, "pwritev", sys_pwritev},
    {286u, "preadv2", sys_preadv2},
    {287u, "pwritev2", sys_pwritev2},
    {0, NULL, NULL},
};
