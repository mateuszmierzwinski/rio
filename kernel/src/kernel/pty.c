#include "kernel/pty.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/ptyname.h"
#include "core/tty.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/signal.h"
#include "kernel/tty.h"
#include "kernel/uspace.h"

/* The signals a terminal raises that `signal.h` does not already name. */
#define SIGHUP 1
#define SIGINT 2

/* The requests only a pseudo-terminal answers. Linux's numbers. */
#define TIOCSCTTY 0x540eu
#define TIOCNOTTY 0x5422u
#define TIOCGPTN 0x80045430u
#define TIOCSPTLCK 0x40045431u

/* The output a program wrote and the master has not read: a pipe's size. */
#define PTY_OUT_BYTES 4096u
/* Distinct opens of one slave (a `dup` or a `fork` shares one). */
#define PTY_SLAVE_FILES 16u
/* How often a writer waiting for room looks again. */
#define PTY_RECHECK_NS 20000000ull

struct pty {
    struct tty line; /* what was typed, edited per `mode` */
    struct ktty_mode mode;
    uint8_t out[PTY_OUT_BYTES];
    uint32_t out_head;
    uint32_t out_count;
    uint32_t index;
    uint32_t owner_uid;  /* who opened the master: who may open the slave */
    uint32_t session;    /* the session it is the controlling terminal of, 0 none */
    uint32_t foreground; /* that session's foreground process group */
    uint16_t rows;
    uint16_t cols;
    bool locked;
    bool master_open;
    bool slave_seen;  /* a slave was opened once: its last close is a hang-up */
    bool eof_pending; /* ^D on an empty line: the next canonical read is 0 */
    uint32_t slave_opens;
    struct file *master;
    struct file *slaves[PTY_SLAVE_FILES];
};

static struct pty *ptys[PTY_MAX];

/* ── readiness ──────────────────────────────────────────────────────────── */

/* Every end may have changed: each file's poll generation moves, and the
 * poller key wakes blocked readers and writers. */
static void announce(struct pty *p) {
    if (p->master != NULL) {
        file_readiness_changed(p->master);
    }
    for (uint32_t i = 0; i < PTY_SLAVE_FILES; i++) {
        if (p->slaves[i] != NULL) {
            file_readiness_changed(p->slaves[i]);
        }
    }
    (void)sched_futex_wake(SCHED_POLLER_KEY, 64u);
}

/* Freed once neither end is open. */
static void free_if_unused(struct pty *p) {
    if (p->master_open || p->slave_opens != 0) {
        return;
    }
    ptys[p->index] = NULL;
    kfree(p);
}

/* ── the output ring (slave writes, master reads) ───────────────────────── */

static bool out_put_byte(struct pty *p, uint8_t b) {
    if (p->out_count == PTY_OUT_BYTES) {
        return false;
    }
    p->out[(p->out_head + p->out_count) % PTY_OUT_BYTES] = b;
    p->out_count++;
    return true;
}

/* Copies output in, LF as CR LF under ONLCR; returns how many of `n` bytes
 * went in whole (a translated LF goes in as both bytes or not at all). */
static uint32_t out_put(struct pty *p, const uint8_t *b, uint32_t n) {
    bool onlcr = ktty_mode_onlcr(&p->mode);
    uint32_t i = 0;
    for (; i < n; i++) {
        bool two = onlcr && b[i] == '\n';
        if (PTY_OUT_BYTES - p->out_count < (two ? 2u : 1u)) {
            break;
        }
        if (two) {
            (void)out_put_byte(p, '\r');
        }
        (void)out_put_byte(p, b[i]);
    }
    return i;
}

static uint32_t out_take(struct pty *p, uint8_t *to, uint32_t n) {
    uint32_t took = 0;
    while (took < n && p->out_count > 0) {
        to[took++] = p->out[p->out_head];
        p->out_head = (p->out_head + 1u) % PTY_OUT_BYTES;
        p->out_count--;
    }
    return took;
}

/* ── the master: what is typed in, what is shown out ────────────────────── */

/* A signal from a key, to the foreground group. */
static void raise_key_signal(struct pty *p, uint32_t signo) {
    if (p->foreground != 0) {
        (void)uspace_signal_group(p->foreground, signo);
    }
}

/* Whether the discipline would take one more byte without dropping it.
 * Canonical input is always taken: a full line drops further characters
 * there, as on Linux, and Enter must still get through. */
static bool input_room(const struct pty *p) {
    return p->line.canonical || p->line.ready + p->line.len < TTY_LINE_MAX - 1u;
}

/* One typed byte through the discipline, its echo shown, its signal sent. */
static void type_byte(struct pty *p, uint8_t byte) {
    uint8_t echo[4];
    uint32_t echo_len = 0;
    enum tty_action a = tty_input(&p->line, byte, echo, &echo_len);
    (void)out_put(p, echo, echo_len); /* echo past a full screen is dropped */
    if (a == TTY_SIGNAL_INTR) {
        raise_key_signal(p, SIGINT);
    } else if (a == TTY_SIGNAL_SUSP) {
        raise_key_signal(p, SIGTSTP);
    } else if (a == TTY_END_OF_FILE) {
        p->eof_pending = true;
    }
}

/* Waits for `ready` on a blocking descriptor, as `write` itself does not:
 * KERR_OK to try again, KERR_AGAIN for a non-blocking caller, KERR_INTR
 * for a signal. */
static int32_t wait_for_room(const struct file *f) {
    if ((f->flags & O_NONBLOCK) != 0) {
        return KERR_AGAIN;
    }
    if (sched_signal_pending()) {
        return KERR_INTR;
    }
    (void)sched_futex_wait(SCHED_POLLER_KEY, timer_ns() + PTY_RECHECK_NS);
    return KERR_OK;
}

/* Typed input. A raw-mode reader that has not caught up holds the writer
 * back (blocking, or EAGAIN) rather than losing keys. */
static int32_t master_write(struct file *f, const void *buf, uint32_t n) {
    struct pty *p = f->priv;
    const uint8_t *from = buf;
    uint32_t took = 0;
    while (n != 0 && !input_room(p)) {
        int32_t rc = wait_for_room(f);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    while (took < n && input_room(p)) {
        type_byte(p, from[took++]);
    }
    announce(p);
    return (int32_t)took;
}

/* Empty is "not yet" while a slave may still write, and `EIO` once the
 * last slave has gone — Linux's answer, which is how a server learns the
 * session is over. */
static int32_t master_read(struct file *f, void *buf, uint32_t n) {
    struct pty *p = f->priv;
    uint32_t took;
    if (p->out_count == 0) {
        return p->slave_seen && p->slave_opens == 0 ? KERR_IO : KERR_AGAIN;
    }
    took = out_take(p, buf, n);
    announce(p);
    return (int32_t)took;
}

static uint32_t master_poll(struct file *f) {
    const struct pty *p = f->priv;
    uint32_t ready = p->out_count != 0 ? EPOLLIN : 0u;
    if (p->slave_seen && p->slave_opens == 0) {
        ready |= EPOLLIN | EPOLLHUP;
    }
    return ready | (input_room(p) ? EPOLLOUT : 0u);
}

/* The session loses its terminal: its leader and foreground group are
 * told (`SIGHUP`, and `SIGCONT` so a stopped job hears it), and the slave
 * reads end of file from now on. */
static void hang_up(struct pty *p) {
    if (p->session != 0) {
        (void)uspace_signal_group(p->session, SIGHUP);
        (void)uspace_signal_group(p->session, SIGCONT);
    }
    if (p->foreground != 0 && p->foreground != p->session) {
        (void)uspace_signal_group(p->foreground, SIGHUP);
        (void)uspace_signal_group(p->foreground, SIGCONT);
    }
    p->session = 0;
    p->foreground = 0;
}

static void master_release(struct file *f) {
    struct pty *p = f->priv;
    p->master_open = false;
    p->master = NULL;
    hang_up(p);
    announce(p);
    free_if_unused(p);
}

/* ── the slave: the terminal a program sees ─────────────────────────────── */

/* Whether the caller may read: only the foreground group of the session
 * this terminal controls; any other reader of it gets `SIGTTIN`. */
static bool may_read(const struct pty *p) {
    struct uproc *me = uspace_current();
    if (me == NULL || p->foreground == 0 || uspace_sid_of(me) != p->session ||
        uspace_pgid_of(me) == p->foreground) {
        return true;
    }
    uspace_deliver_signal(me, SIGTTIN);
    return false;
}

/* What a read takes now: a whole line (canonical) or what is there (raw,
 * VMIN 1); `KERR_AGAIN` when that is nothing yet. */
static int32_t take_input(struct pty *p, void *buf, uint32_t n) {
    uint32_t got;
    if (p->line.canonical && !tty_has_line(&p->line) && p->eof_pending) {
        p->eof_pending = false;
        return 0;
    }
    got = tty_take_line(&p->line, buf, n);
    if (got == 0) {
        bool vmin_zero = !p->line.canonical && p->mode.cc[KTTY_VMIN] == 0u;
        return vmin_zero ? 0 : KERR_AGAIN;
    }
    announce(p); /* room to type into again */
    return (int32_t)got;
}

static int32_t slave_read(struct file *f, void *buf, uint32_t n) {
    struct pty *p = f->priv;
    if (!p->master_open) {
        return 0; /* hung up: end of file, as Linux's slave answers */
    }
    if (n == 0) {
        return 0;
    }
    return may_read(p) ? take_input(p, buf, n) : KERR_AGAIN;
}

/* Output waits for room rather than answering `EAGAIN` to a blocking
 * writer: `write` does not retry, and a program's standard output is
 * blocking, so `EAGAIN` there is a write that failed. */
static int32_t slave_write(struct file *f, const void *buf, uint32_t n) {
    struct pty *p = f->priv;
    for (;;) {
        uint32_t put;
        if (!p->master_open) {
            return KERR_IO;
        }
        put = out_put(p, buf, n);
        if (put != 0 || n == 0) {
            announce(p);
            return (int32_t)put;
        }
        int32_t rc = wait_for_room(f);
        if (rc != KERR_OK) {
            return rc;
        }
    }
}

static bool input_ready(const struct pty *p) {
    if (p->line.canonical) {
        return tty_has_line(&p->line) || p->eof_pending;
    }
    return p->line.ready != 0;
}

static uint32_t slave_poll(struct file *f) {
    const struct pty *p = f->priv;
    if (!p->master_open) {
        return EPOLLIN | EPOLLHUP;
    }
    return (input_ready(p) ? EPOLLIN : 0u) | (p->out_count < PTY_OUT_BYTES ? EPOLLOUT : 0u);
}

static void slave_release(struct file *f) {
    struct pty *p = f->priv;
    for (uint32_t i = 0; i < PTY_SLAVE_FILES; i++) {
        if (p->slaves[i] == f) {
            p->slaves[i] = NULL;
        }
    }
    p->slave_opens--;
    announce(p); /* the master may now read EIO */
    free_if_unused(p);
}

/* ── requests ───────────────────────────────────────────────────────────── */

/* A mode this terminal honours: what the console honours, with output
 * untranslated allowed, and of the raw-read settings only VMIN 0 or 1 with
 * no VTIME (no timer is kept here). */
static int32_t set_mode(struct pty *p, const struct ktty_mode *m) {
    if (!ktty_mode_acceptable(m, true) || m->cc[KTTY_VMIN] > 1u || m->cc[KTTY_VTIME] != 0u) {
        return KERR_INVAL;
    }
    p->mode = *m;
    ktty_apply_mode(&p->line, m);
    announce(p); /* leaving canonical mode may have made input ready */
    return 0;
}

static int32_t copy_u32_out(virt_t arg, uint32_t v) {
    return uspace_copy_out(arg, &v, sizeof v) == KERR_OK ? 0 : KERR_FAULT;
}

static int32_t mode_ioctl(struct pty *p, uint32_t request, virt_t arg) {
    struct ktty_mode m;
    int32_t rc;
    switch (request) {
    case TCGETS:
        return ktty_copy_mode_out(arg, &p->mode);
    case TCSETS:
    case TCSETSW:
    case TCSETSF:
        rc = ktty_copy_mode_in(arg, &m);
        return rc != 0 ? rc : set_mode(p, &m);
    case FIONREAD_REQ:
        return copy_u32_out(arg, p->line.ready);
    default:
        return KERR_NOTTY;
    }
}

static int32_t window_ioctl(struct pty *p, uint32_t request, virt_t arg) {
    struct user_winsize ws = {.rows = p->rows, .cols = p->cols};
    if (request == TIOCGWINSZ) {
        return uspace_copy_out(arg, &ws, sizeof ws) == KERR_OK ? 0 : KERR_FAULT;
    }
    if (uspace_copy_in(&ws, arg, sizeof ws) != KERR_OK) {
        return KERR_FAULT;
    }
    p->rows = ws.rows;
    p->cols = ws.cols;
    /* SIGWINCH is not sent: nothing here redraws on it yet. */
    return 0;
}

/* `TIOCSCTTY`: a session leader with no controlling terminal takes this
 * one, which must not already control another session. */
static int32_t make_controlling(struct pty *p) {
    struct uproc *me = uspace_current();
    uint32_t sid = uspace_sid_of(me);
    if (me == NULL || uspace_pid_of(me) != sid || (p->session != 0 && p->session != sid)) {
        return KERR_PERM;
    }
    for (uint32_t i = 0; i < PTY_MAX; i++) {
        if (ptys[i] != NULL && ptys[i] != p && ptys[i]->session == sid) {
            return KERR_PERM;
        }
    }
    p->session = sid;
    p->foreground = uspace_pgid_of(me);
    return 0;
}

/* The foreground group, which only the session it controls may ask for
 * or move. */
static int32_t group_ioctl(struct pty *p, uint32_t request, virt_t arg) {
    uint32_t pgid;
    if (p->session == 0 || uspace_sid_of(uspace_current()) != p->session) {
        return KERR_NOTTY;
    }
    if (request == TIOCGPGRP) {
        return copy_u32_out(arg, p->foreground);
    }
    if (uspace_copy_in(&pgid, arg, sizeof pgid) != KERR_OK) {
        return KERR_FAULT;
    }
    p->foreground = pgid;
    return 0;
}

static int32_t slave_ioctl(struct file *f, uint32_t request, virt_t arg) {
    struct pty *p = f->priv;
    switch (request) {
    case TIOCGWINSZ:
    case TIOCSWINSZ:
        return window_ioctl(p, request, arg);
    case TIOCGPGRP:
    case TIOCSPGRP:
        return group_ioctl(p, request, arg);
    case TIOCSCTTY:
        return make_controlling(p);
    case TIOCNOTTY:
        return 0; /* the session keeps it: only its leader leaving ends that */
    default:
        return mode_ioctl(p, request, arg);
    }
}

static int32_t master_ioctl(struct file *f, uint32_t request, virt_t arg) {
    struct pty *p = f->priv;
    uint32_t v;
    switch (request) {
    case TIOCGPTN:
        return copy_u32_out(arg, p->index);
    case TIOCSPTLCK:
        if (uspace_copy_in(&v, arg, sizeof v) != KERR_OK) {
            return KERR_FAULT;
        }
        p->locked = v != 0;
        return 0;
    case TIOCGWINSZ:
    case TIOCSWINSZ:
        return window_ioctl(p, request, arg);
    default:
        return mode_ioctl(p, request, arg);
    }
}

static const struct file_ops master_ops = {
    .read = master_read,
    .write = master_write,
    .poll = master_poll,
    .ioctl = master_ioctl,
    .release = master_release,
};

static const struct file_ops slave_ops = {
    .read = slave_read,
    .write = slave_write,
    .poll = slave_poll,
    .ioctl = slave_ioctl,
    .release = slave_release,
};

/* ── opening ────────────────────────────────────────────────────────────── */

/* A new pair in the first free slot, or NULL. */
static struct pty *new_pair(void) {
    for (uint32_t i = 0; i < PTY_MAX; i++) {
        if (ptys[i] == NULL) {
            struct pty *p = kzalloc(sizeof *p);
            if (p == NULL) {
                return NULL;
            }
            tty_init(&p->line);
            ktty_default_mode(&p->mode);
            p->index = i;
            p->rows = 24u;
            p->cols = 80u;
            p->locked = true;
            p->master_open = true;
            p->owner_uid = uspace_euid();
            ptys[i] = p;
            return p;
        }
    }
    return NULL;
}

int pty_open_master(uint32_t flags) {
    struct pty *p = new_pair();
    struct file *f;
    int fd;
    if (p == NULL) {
        return KERR_NOSPC;
    }
    f = file_new(&master_ops, p, flags);
    if (f == NULL) {
        p->master_open = false;
        free_if_unused(p);
        return KERR_NOMEM;
    }
    p->master = f;
    fd = fd_install(f);
    if (fd < 0) {
        file_put(f); /* releases the pair with it */
    }
    return fd;
}

/* The number in `/dev/pts/<n>`, or PTY_MAX when the path is not one. */
static uint32_t slave_number(const char *path) {
    return ptyname_number(path, PTY_MAX);
}

bool pty_is_slave_path(const char *path) {
    return path != NULL && slave_number(path) < PTY_MAX;
}

/* A free slave slot, or PTY_SLAVE_FILES when every one is taken. */
static uint32_t free_slave_slot(const struct pty *p) {
    for (uint32_t i = 0; i < PTY_SLAVE_FILES; i++) {
        if (p->slaves[i] == NULL) {
            return i;
        }
    }
    return PTY_SLAVE_FILES;
}

/* One more open of the slave, counted before it is installed, so its
 * release always has something to undo. */
static int open_slave(struct pty *p, uint32_t flags) {
    uint32_t slot = free_slave_slot(p);
    struct file *f;
    int fd;
    if (slot == PTY_SLAVE_FILES) {
        return KERR_BUSY;
    }
    f = file_new(&slave_ops, p, flags);
    if (f == NULL) {
        return KERR_NOMEM;
    }
    p->slaves[slot] = f;
    p->slave_opens++;
    p->slave_seen = true;
    fd = fd_install(f);
    if (fd < 0) {
        file_put(f);
    }
    return fd;
}

int pty_open_slave_path(const char *path, uint32_t flags) {
    uint32_t n = slave_number(path);
    struct pty *p = n < PTY_MAX ? ptys[n] : NULL;
    if (p == NULL || !p->master_open) {
        return KERR_NOENT;
    }
    if (uspace_euid() != 0u && uspace_euid() != p->owner_uid) {
        return KERR_ACCES;
    }
    return p->locked ? KERR_IO : open_slave(p, flags);
}

int pty_open_controlling(uint32_t flags) {
    uint32_t sid = uspace_sid_of(uspace_current());
    for (uint32_t i = 0; sid != 0 && i < PTY_MAX; i++) {
        if (ptys[i] != NULL && ptys[i]->session == sid && ptys[i]->master_open) {
            return open_slave(ptys[i], flags);
        }
    }
    return KERR_NXIO;
}
