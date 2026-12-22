/* ports — see ports.h. Everything here runs under the kernel lock; a call
 * that waits lets it go only in `wait_for`, and every pointer it holds across
 * that wait is held by a reference: the call's own file (`fd_use`), the end
 * that file is, and the port that end is of. */
#include "kernel/ports.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/portq.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/membership.h"
#include "kernel/procfs.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"
#include "lib/ktext.h"

#define DEVICE_PREFIX "/dev/port/"
#define MAJOR 240u /* Linux's "local/experimental", as the named areas' */
#define MINOR_NEW 33u
#define MINOR_FIRST 96u
#define WAIT_RECHECK_NS 20000000ull /* each wait bounded, as a blocked read's: no wake is relied on */
/* What all ports together may hold: a queue's 2 MiB times the descriptors one
 * process may have would be half a gigabyte of the kernel's memory. */
#define PORTS_QUEUED_MAX (32u << 20)

struct port;

/* One open descriptor's view of a port: which end it is. */
struct port_end {
    struct port *port;
    struct file *file;
    struct port_end *next;
    bool receives; /* the receiving end: at most one a port */
    bool sends;    /* may PORT_SEND */
};

struct port {
    struct portq queue;
    struct port_end *ends;
    uint32_t refs;    /* its ends, and the named table's hold */
    uint32_t senders; /* ends that only send */
    bool named;
    bool receiving;
    bool had_senders; /* a private port ends only after it had some */
    uint64_t sent, received;
};

struct named_port {
    char name[AREAPOLICY_NAME_MAX + 1u];
    char device[sizeof DEVICE_PREFIX + AREAPOLICY_NAME_MAX];
    struct port *port; /* NULL: dropped, or never loaded */
    uint32_t members;
    struct areapolicy_member member[AREAPOLICY_MEMBERS_MAX];
    bool has_device;
};

static struct named_port table[PORTS_NAMED_MAX];
static uint32_t queued_bytes, private_ports;

static void handle_let_go(void *handle) {
    file_put(handle);
}

static const struct portq_ports queue_ports = {.alloc = kmalloc, .release = kfree, .let_go = handle_let_go};

/* ── ports and their ends ─────────────────────────────────────────────────── */

static struct port *port_new(bool named) {
    struct port *p = kzalloc((uint32_t)sizeof *p);
    if (p != NULL) {
        portq_init(&p->queue);
        p->named = named;
        private_ports += named ? 0u : 1u;
    }
    return p;
}

static void port_put(struct port *p) {
    if (--p->refs != 0) {
        return;
    }
    queued_bytes -= p->queue.bytes;
    portq_clear(&p->queue, &queue_ports);
    private_ports -= p->named ? 0u : 1u;
    kfree(p);
}

/* Tells every end of p, and anybody waiting, that what p can do changed. */
static void wake(struct port *p) {
    for (struct port_end *e = p->ends; e != NULL; e = e->next) {
        file_readiness_changed(e->file);
    }
    (void)sched_futex_wake(SCHED_POLLER_KEY, 64u);
}

/* f becomes an end of p. */
static int end_attach(struct port *p, struct file *f, bool receives, bool sends) {
    struct port_end *e = kzalloc((uint32_t)sizeof *e);
    if (e == NULL) {
        return KERR_NOMEM;
    }
    e->port = p, e->file = f, e->receives = receives, e->sends = sends;
    e->next = p->ends, p->ends = e;
    p->refs++;
    p->receiving = p->receiving || receives;
    if (sends && !receives) {
        p->senders++, p->had_senders = true;
    }
    f->priv = e;
    return KERR_OK;
}

static void end_unlink(struct port_end *e) {
    struct port_end **at = &e->port->ends;
    while (*at != e) {
        at = &(*at)->next;
    }
    *at = e->next;
}

/* The receiving end went: what it did not take is thrown away and its handles
 * given back. A handle given back may be a send end of this very port, whose
 * release puts the port: the going end's own reference, put only after this
 * by `port_release`, keeps it meanwhile. */
static void receiver_gone(struct port *p) {
    p->receiving = false;
    queued_bytes -= p->queue.bytes;
    portq_clear(&p->queue, &queue_ports);
    wake(p);
}

static void port_release(struct file *f) {
    struct port_end *e = f->priv;
    struct port *p = e->port;
    end_unlink(e);
    if (e->receives) {
        receiver_gone(p);
    } else if (e->sends) {
        p->senders--;
        wake(p);
    }
    kfree(e);
    port_put(p);
}

/* A private port's end: no senders left (it had some), nothing queued. */
static bool at_end(const struct port *p) {
    return !p->named && p->had_senders && p->senders == 0 && portq_peek(&p->queue) == NULL;
}

static bool has_room(const struct port *p, uint32_t bytes) {
    return portq_has_room(&p->queue, bytes) && queued_bytes + bytes + PORTQ_OVERHEAD <= PORTS_QUEUED_MAX;
}

/* ── handles ─────────────────────────────────────────────────────────────── */

static const struct file_ops port_ops;

static struct port_end *end_of(const struct file *f) {
    return f->ops == &port_ops ? f->priv : NULL;
}

/* A new descriptor that may only send to p: what a receiving end becomes
 * when it is sent. */
static struct file *send_end_new(struct port *p) {
    struct file *f = file_new(&port_ops, NULL, O_WRONLY);
    if (f != NULL && end_attach(p, f, false, true) != KERR_OK) {
        file_discard(f);
        f = NULL;
    }
    return f;
}

/* What the sender's descriptor fd travels as, with a reference of its own:
 * the file itself, or a send end for a private port's receiving end.
 * EBADF for no descriptor; EINVAL for a named port's receiving end. */
static int handle_of(int32_t fd, struct file **out) {
    struct file *f = fd_get(fd);
    struct port_end *e = f != NULL ? end_of(f) : NULL;
    if (f == NULL) {
        return KERR_BADF;
    }
    if (e == NULL || !e->receives) {
        *out = file_get(f);
        return KERR_OK;
    }
    if (e->port->named) {
        return KERR_INVAL;
    }
    *out = send_end_new(e->port);
    return *out != NULL ? KERR_OK : KERR_NOMEM;
}

static int take_handles(struct portq_message *m, const int32_t *fds, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        struct file *h = NULL;
        int rc = handle_of(fds[i], &h);
        if (rc != KERR_OK) {
            return rc;
        }
        (void)portq_add_handle(m, h); /* n was checked against the limit */
    }
    return KERR_OK;
}

static void close_all(const int32_t *fds, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        (void)fd_close(fds[i]);
    }
}

/* Each of m's handles as a new close-on-exec descriptor of the caller's. The
 * message keeps its own references; on failure nothing stays installed. */
static int install_handles(const struct portq_message *m, int32_t *fds) {
    for (uint32_t i = 0; i < m->handles; i++) {
        int fd = fd_install(file_get(m->handle[i])); /* takes that reference, also on failure */
        if (fd < 0) {
            close_all(fds, i);
            return fd;
        }
        fds[i] = fd;
        fd_set_cloexec(fd, true);
    }
    return KERR_OK;
}

/* ── sending and receiving ───────────────────────────────────────────────── */

/* After "not now": EAGAIN for a non-blocking descriptor, EINTR for a pending
 * signal, else a bounded sleep until something changes, and 0. */
static int wait_for(const struct file *f) {
    if ((f->flags & O_NONBLOCK) != 0) {
        return KERR_AGAIN;
    }
    if (sched_signal_pending()) {
        return KERR_INTR;
    }
    (void)sched_futex_wait(SCHED_POLLER_KEY, timer_ns() + WAIT_RECHECK_NS);
    return KERR_OK;
}

static int read_request(virt_t arg, struct port_message *pm) {
    if (uspace_copy_in(pm, arg, (uint32_t)sizeof *pm) != KERR_OK) {
        return KERR_FAULT;
    }
    return pm->flags != 0 ? KERR_INVAL : KERR_OK;
}

/* The message the caller asked to send, its handles taken; NULL with *rc. */
static struct portq_message *build_message(const struct port_message *pm, int *rc) {
    int32_t fds[PORTQ_HANDLES_MAX];
    struct portq_message *m;
    if ((*rc = portq_check(pm->bytes, pm->handles)) != KERR_OK) {
        return NULL;
    }
    m = portq_new(&queue_ports, pm->code, pm->bytes);
    if (m == NULL) {
        *rc = KERR_NOMEM;
        return NULL;
    }
    *rc = uspace_copy_in(m->data, (virt_t)pm->data, pm->bytes) != KERR_OK ||
                  uspace_copy_in(fds, (virt_t)pm->handle, pm->handles * 4u) != KERR_OK
              ? KERR_FAULT
              : take_handles(m, fds, pm->handles);
    if (*rc != KERR_OK) {
        portq_free(&queue_ports, m);
        m = NULL;
    }
    return m;
}

/* m queued at e's port, waiting while it is full; m is the port's or given
 * back. */
static int queue_message(struct port_end *e, struct portq_message *m) {
    struct port *p = e->port;
    int rc;
    for (;;) {
        if (!p->receiving) {
            rc = KERR_PIPE;
            break;
        }
        if (has_room(p, m->bytes) && portq_push(&p->queue, m) == KERR_OK) {
            queued_bytes += portq_charge(m);
            p->sent++;
            wake(p);
            return KERR_OK;
        }
        if ((rc = wait_for(e->file)) != KERR_OK) {
            break;
        }
    }
    portq_free(&queue_ports, m);
    return rc;
}

static int port_send(struct port_end *e, virt_t arg) {
    struct port_message pm;
    struct portq_message *m;
    int rc;
    if (!e->sends) {
        return KERR_BADF;
    }
    if ((rc = read_request(arg, &pm)) != KERR_OK) {
        return rc;
    }
    m = build_message(&pm, &rc);
    return m == NULL ? rc : queue_message(e, m);
}

/* The oldest message, waiting while there is none; NULL with *rc 0 at the
 * end, or with the wait's error. */
static struct portq_message *next_message(struct port_end *e, int *rc) {
    for (;;) {
        struct portq_message *m = portq_peek(&e->port->queue);
        if (m != NULL || at_end(e->port)) {
            *rc = KERR_OK;
            return m;
        }
        if ((*rc = wait_for(e->file)) != KERR_OK) {
            return NULL;
        }
    }
}

/* m's bytes, handles and sizes to the caller; on failure nothing of it is
 * installed and m keeps its handles. */
static int deliver(struct port_message *pm, struct portq_message *m, virt_t arg) {
    int32_t fds[PORTQ_HANDLES_MAX];
    int rc;
    if (uspace_copy_out((virt_t)pm->data, m->data, m->bytes) != KERR_OK) {
        return KERR_FAULT;
    }
    if ((rc = install_handles(m, fds)) != KERR_OK) {
        return rc;
    }
    pm->code = m->code, pm->bytes = m->bytes, pm->handles = m->handles;
    if (uspace_copy_out((virt_t)pm->handle, fds, m->handles * 4u) != KERR_OK ||
        uspace_copy_out(arg, pm, (uint32_t)sizeof *pm) != KERR_OK) {
        close_all(fds, m->handles);
        return KERR_FAULT;
    }
    return KERR_OK;
}

/* Too little room for m: the sizes it needs, and EMSGSIZE. */
static int say_needed(struct port_message *pm, const struct portq_message *m, virt_t arg) {
    pm->code = m->code, pm->bytes = m->bytes, pm->handles = m->handles;
    return uspace_copy_out(arg, pm, (uint32_t)sizeof *pm) != KERR_OK ? KERR_FAULT : KERR_MSGSIZE;
}

/* Takes m out for delivery, and puts it back at the head if it fails: a
 * receive that faults on its own buffers loses nothing. */
static int hand_over(struct port_end *e, struct port_message *pm, virt_t arg) {
    struct port *p = e->port;
    struct portq_message *m = portq_pop(&p->queue);
    int rc;
    queued_bytes -= portq_charge(m);
    rc = deliver(pm, m, arg);
    if (rc != KERR_OK && p->receiving) {
        portq_return(&p->queue, m);
        queued_bytes += portq_charge(m);
        return rc;
    }
    portq_free(&queue_ports, m); /* delivered: its handles' references are given back, the receiver has its own */
    p->received += rc == KERR_OK ? 1u : 0u;
    wake(p);
    return rc == KERR_OK ? 1 : rc;
}

static int port_receive(struct port_end *e, virt_t arg) {
    struct port_message pm;
    struct portq_message *m;
    int rc;
    if (!e->receives) {
        return KERR_BADF;
    }
    if ((rc = read_request(arg, &pm)) != KERR_OK) {
        return rc;
    }
    m = next_message(e, &rc);
    if (m == NULL) {
        return rc; /* 0 at the end */
    }
    if (m->bytes > pm.bytes || m->handles > pm.handles) {
        return say_needed(&pm, m, arg);
    }
    return hand_over(e, &pm, arg);
}

/* ── the descriptor's operations ─────────────────────────────────────────── */

static int32_t port_ioctl(struct file *f, uint32_t request, virt_t arg) {
    switch (request) {
    case PORT_SEND:
        return port_send(f->priv, arg);
    case PORT_RECEIVE:
        return port_receive(f->priv, arg);
    default:
        return KERR_NOTTY;
    }
}

static uint32_t port_poll(struct file *f) {
    const struct port_end *e = f->priv;
    const struct port *p = e->port;
    uint32_t ready = 0;
    if (e->receives) {
        ready |= portq_peek(&p->queue) != NULL ? EPOLLIN : 0u;
        ready |= at_end(p) ? EPOLLIN | EPOLLHUP : 0u;
    }
    if (e->sends) {
        ready |= !p->receiving ? EPOLLERR | EPOLLHUP : has_room(p, 0) ? EPOLLOUT : 0u;
    }
    return ready;
}

/* `/dev/port-new`: a private port, received from by its opener. */
static int32_t open_new(struct file *f) {
    struct port *p;
    int rc;
    if ((f->flags & O_ACCMODE) == O_WRONLY) {
        return KERR_INVAL;
    }
    if ((p = port_new(false)) == NULL) {
        return KERR_NOMEM;
    }
    rc = end_attach(p, f, true, (f->flags & O_ACCMODE) == O_RDWR);
    if (rc != KERR_OK) {
        private_ports--;
        kfree(p);
    }
    return rc;
}

/* Whether the caller is a member of n in that role: an owner to receive. */
static bool is_member_as(const struct named_port *n, bool owner) {
    const struct uproc *me = uspace_current();
    for (uint32_t i = 0; me != NULL && i < n->members; i++) {
        if (n->member[i].owns == owner && membership_holds(me, &n->member[i])) {
            return true;
        }
    }
    return false;
}

/* `/dev/port/<name>`: O_RDONLY by an owner to receive, O_WRONLY by a sender. */
static int32_t open_named(struct file *f) {
    struct named_port *n = f->priv;
    uint32_t mode = f->flags & O_ACCMODE;
    bool owner = mode == O_RDONLY;
    if (n->port == NULL) {
        return KERR_NOENT;
    }
    if (mode == O_RDWR) {
        return KERR_INVAL;
    }
    if (!is_member_as(n, owner)) {
        return KERR_ACCES;
    }
    if (owner && n->port->receiving) {
        return KERR_BUSY;
    }
    return end_attach(n->port, f, owner, !owner);
}

/* The chardev's open: f->priv is what was registered, the named port or NULL
 * for /dev/port-new, and becomes the end. Files the kernel makes (send ends)
 * are never opened. */
static int32_t port_open(struct file *f) {
    return f->priv == NULL ? open_new(f) : open_named(f);
}

static const struct file_ops port_ops = {
    .kind = "anon_inode:[port]",
    .open = port_open,
    .ioctl = port_ioctl,
    .poll = port_poll,
    .release = port_release,
};

/* ── the policy ───────────────────────────────────────────────────────────── */

static struct named_port *find(const char *name) {
    for (uint32_t i = 0; i < PORTS_NAMED_MAX; i++) {
        if (table[i].name[0] != '\0' && ktext_same(table[i].name, name)) {
            return &table[i];
        }
    }
    return NULL;
}

static struct named_port *free_slot(void) {
    for (uint32_t i = 0; i < PORTS_NAMED_MAX; i++) {
        if (table[i].name[0] == '\0') {
            return &table[i];
        }
    }
    return NULL;
}

/* Its node, the first time the name is loaded: everyone may try (0666); the
 * policy, not the bits, decides. */
static int give_device(struct named_port *n, uint32_t slot) {
    struct chardev d = {.ops = &port_ops, .priv = n, .owner = {.mode = 0666u}, .major = MAJOR,
                        .minor = MINOR_FIRST + slot};
    int rc;
    if (n->has_device) {
        return KERR_OK;
    }
    kfmt_snprintf(n->device, sizeof n->device, "%s%s", DEVICE_PREFIX, n->name);
    d.path = n->device;
    rc = chardev_register(&d);
    n->has_device = rc == KERR_OK;
    return rc;
}

static int make_port(struct named_port *n) {
    n->port = port_new(true);
    if (n->port == NULL) {
        return KERR_NOMEM;
    }
    n->port->refs = 1; /* the table's */
    return KERR_OK;
}

int ports_load(const struct areapolicy_line *line) {
    struct named_port *n = find(line->name);
    int rc;
    if (n == NULL && (n = free_slot()) == NULL) {
        return KERR_NOSPC;
    }
    ktext_copy(n->name, line->name, sizeof n->name);
    rc = n->port == NULL ? make_port(n) : KERR_OK;
    rc = rc != KERR_OK ? rc : give_device(n, (uint32_t)(n - table));
    if (rc != KERR_OK) {
        return rc;
    }
    n->members = line->members;
    for (uint32_t i = 0; i < line->members; i++) {
        n->member[i] = line->member[i];
    }
    return KERR_OK;
}

int ports_drop(const char *name) {
    struct named_port *n = find(name);
    if (n == NULL || n->port == NULL) {
        return KERR_NOENT;
    }
    port_put(n->port); /* its open ends keep it while they last */
    n->port = NULL, n->members = 0;
    return KERR_OK;
}

/* ── /proc/ports ─────────────────────────────────────────────────────────── */

static uint32_t list_one(const struct named_port *n, char *out, uint32_t room) {
    const struct port *p = n->port;
    return (uint32_t)kfmt_snprintf(out, room, "%s %s, %u senders, %u queued (%u bytes), %llu sent, %llu received\n",
                                   n->name, p->receiving ? "received" : "no receiver", p->senders,
                                   p->queue.messages, p->queue.bytes, (unsigned long long)p->sent,
                                   (unsigned long long)p->received);
}

static uint32_t ports_file(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < PORTS_NAMED_MAX && at < room; i++) {
        if (table[i].port != NULL) {
            at += list_one(&table[i], out + at, room - at);
        }
    }
    if (at < room) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, "private: %u ports; all queues: %u bytes\n",
                                      private_ports, queued_bytes);
    }
    return at < room ? at : room;
}

int ports_install(void) {
    static const struct chardev port_new_dev = {.path = "/dev/port-new", .ops = &port_ops,
                                                .owner = {.mode = 0666u}, .major = MAJOR, .minor = MINOR_NEW};
    int rc = chardev_register(&port_new_dev);
    return rc != KERR_OK ? rc : procfs_add("/proc/ports", ports_file);
}
