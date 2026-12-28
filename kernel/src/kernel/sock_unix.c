/* Unix-domain sockets: two programs on this machine talking over a socket.
 *
 * **Why there is a third protocol rather than a loopback shortcut.** The
 * stack already carries traffic to 127.0.0.1, so a local conversation was
 * *possible* — over IP, with checksums, a port space shared with the
 * network, and a listener reachable by anything that can reach this host. A
 * unix socket is a different guarantee: the name is not on the network at
 * all, so nothing outside the machine can connect to it, and the bytes never
 * touch the IP stack.
 *
 * Both kinds are here. `SOCK_STREAM` is a pair of rings, one per direction,
 * which is what makes a half-close meaningful: the writer's end closing must
 * let the reader drain what is already buffered and *then* see end of file.
 * `SOCK_DGRAM` keeps whole messages with their sender's name, because a
 * datagram socket that joined its messages together would be a stream with
 * extra steps.
 *
 * **The name is interned, not a filesystem node.** Linux makes a socket
 * inode, so the path is visible to `ls` and removed with `unlink`. This
 * kernel's root filesystem is frequently read-only — it is an SD card
 * mounted at boot — so a bind that needed to create a file would fail on
 * exactly the machine this is for. Names therefore live in a kernel table,
 * which is **fully correct for the abstract namespace** (a name whose first
 * byte is NUL, which never had a filesystem entry even on Linux) and a
 * documented approximation for a path: the socket works, and `stat` on the
 * path does not find it. The deviation is in CLAUDE.md rather than only
 * here.
 */
#include "kernel/socket.h"

#include "core/bytes.h"
#include "core/errno.h"
#include "kernel/mem.h"
#include "kernel/file.h"
#include "kernel/sched.h"
#include "kernel/unix_rights.h"

#include <stddef.h>

/* How much one direction of a stream holds before a writer blocks, and how
 * many datagrams a message socket queues.
 *
 * A stream's buffer is the whole of its flow control: a writer that fills it
 * waits for the reader, which is the back pressure a local socket is
 * expected to have. 4 KiB is a page, which is the unit everything else here
 * allocates in. */
#define STREAM_BYTES 4096u
#define DGRAM_QUEUE 8u
#define DGRAM_BYTES 2048u

/* One direction of a stream: a ring, and whether the end that writes into it
 * has gone. `shut` is what separates "nothing to read yet" from "nothing
 * more will ever arrive", and a reader that could not tell them apart would
 * either block for ever at end of file or report end of file on an idle
 * connection. */
struct pipe_half {
    uint8_t data[STREAM_BYTES];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    bool shut;
    /* Every byte ever written into it and taken out of it: positions in the
     * stream, by which the files in flight know where their message begins. */
    uint64_t written;
    uint64_t taken;
    struct unix_rights *first; /* files in flight, oldest message first */
    struct unix_rights *last;
};

/* A queued datagram, with its sender so that `recvfrom` can say who sent it.
 * An unbound sender has no name, which is ordinary — a client need not bind
 * — and is reported as an empty address rather than as a failure. */
struct dgram {
    uint8_t data[DGRAM_BYTES];
    uint32_t len;
    uint16_t from;
    struct unix_rights *rights; /* the files that came with it, or NULL */
};

/* A unix socket's own state.
 *
 * `peer` is the other end of a connected stream, and the two point at each
 * other. The pair is what makes a close visible to the far side: releasing
 * one marks the other's incoming half shut and wakes it, so the peer learns
 * at once rather than on a timeout. */
struct unix_sock {
    struct sock *peer;
    bool paired; /* datagrams without a name go to the peer (`socketpair`) */
    /* Which half this socket reads from and which it writes into. A stream
     * pair allocates two and crosses them over, so neither end needs to know
     * which of the two it was given. */
    struct pipe_half *in;
    struct pipe_half *out;
    /* A listener's queue of sockets that have connected and not yet been
     * accepted. */
    struct sock *pending[8];
    uint32_t pending_count;
    uint32_t backlog;
    bool listening;
    /* Datagrams waiting, for SOCK_DGRAM. */
    struct dgram *queue;
    uint32_t queue_count;
    uint32_t queue_head;
    /* The files that came with what the last receive read, until recvmsg
     * takes them (unix_take_arrived); a receive that is not a recvmsg leaves
     * them, and the next receive or the close lets them go, as Linux drops
     * files read without room for them. */
    struct unix_rights *arrived;
    /* Every unix socket there is, for the collector of unreachable ones
     * (below): the socket this state is of, its neighbours in the list, and
     * the collector's own two marks. */
    struct sock *self;
    struct unix_sock *before, *after;
    uint32_t held_in_flight; /* references to its file that are files in flight */
    bool reachable;
};

static struct unix_sock *every; /* the list's first */

static struct unix_sock *un(struct sock *s) {
    return s->proto;
}

/* ── the name table ─────────────────────────────────────────────────────── */

/* Names are compared by bytes and length, never as C strings: an abstract
 * name begins with NUL, so `strcmp` would call every one of them equal. */
struct unix_name_slot {
    char name[UNIX_NAME_MAX];
    uint32_t len;
    struct sock *owner;
    bool used;
};

static struct unix_name_slot names[UNIX_NAMES];

/* The table slot an index names, or NULL.
 *
 * **Every use of an index goes through this.** `owner_of` used to bounds
 * check and return NULL, and a caller then tested that against NULL and
 * indexed the array itself — so an index past the end passed the test (there
 * is no owner) and the write that followed landed past `names`. The static
 * analyser found it, which is the second real defect that suite has caught
 * in this tree. Returning the slot rather than a field is what makes the
 * check impossible to skip: there is no index arithmetic outside this
 * function to get wrong. */
static struct unix_name_slot *slot_of(uint16_t index) {
    if (index == 0 || index > UNIX_NAMES || !names[index - 1u].used) {
        return NULL;
    }
    return &names[index - 1u];
}

/* The socket listening on a name, or NULL. */
static struct sock *owner_of(uint16_t index) {
    struct unix_name_slot *slot = slot_of(index);
    return slot != NULL ? slot->owner : NULL;
}

static bool same_name(uint32_t i, const char *name, uint32_t len) {
    if (!names[i].used || names[i].len != len) {
        return false;
    }
    for (uint32_t k = 0; k < len; k++) {
        if (names[i].name[k] != name[k]) {
            return false;
        }
    }
    return true;
}

uint16_t unix_name_intern(const char *name, uint32_t len, bool create) {
    if (name == NULL || len == 0 || len > UNIX_NAME_MAX) {
        return 0;
    }
    for (uint32_t i = 0; i < UNIX_NAMES; i++) {
        if (same_name(i, name, len)) {
            return (uint16_t)(i + 1u);
        }
    }
    if (!create) {
        return 0;
    }
    for (uint32_t i = 0; i < UNIX_NAMES; i++) {
        if (names[i].used) {
            continue;
        }
        for (uint32_t k = 0; k < len; k++) {
            names[i].name[k] = name[k];
        }
        names[i].len = len;
        names[i].used = true;
        names[i].owner = NULL;
        return (uint16_t)(i + 1u);
    }
    return 0;
}

const char *unix_name_at(uint16_t index, uint32_t *len) {
    struct unix_name_slot *slot = slot_of(index);
    if (slot == NULL) {
        return NULL;
    }
    if (len != NULL) {
        *len = slot->len;
    }
    return slot->name;
}

void unix_name_release(uint16_t index) {
    struct unix_name_slot *slot = slot_of(index);
    if (slot != NULL) {
        slot->used = false;
        slot->owner = NULL;
    }
}


/* ── the rings ──────────────────────────────────────────────────────────── */

/* Bytes into and out of the ring in at most two runs each (to the ring's end, then from its start):
 * a byte at a time was most of what a browser's `sendmsg` cost, under the kernel lock. */
static uint32_t half_write(struct pipe_half *h, const uint8_t *src, uint32_t n) {
    uint32_t room = STREAM_BYTES - h->count;
    uint32_t take = n < room ? n : room;
    uint32_t first = take < STREAM_BYTES - h->tail ? take : STREAM_BYTES - h->tail;
    memcpy(h->data + h->tail, src, first);
    memcpy(h->data, src + first, take - first);
    h->tail = (h->tail + take) % STREAM_BYTES;
    h->count += take;
    h->written += take;
    return take;
}

static uint32_t half_read(struct pipe_half *h, uint8_t *dst, uint32_t n) {
    uint32_t take = n < h->count ? n : h->count;
    uint32_t first = take < STREAM_BYTES - h->head ? take : STREAM_BYTES - h->head;
    memcpy(dst, h->data + h->head, first);
    memcpy(dst + first, h->data, take - first);
    h->head = (h->head + take) % STREAM_BYTES;
    h->count -= take;
    h->taken += take;
    return take;
}

/* ── files in flight ────────────────────────────────────────────────────── */

/* A message's files queued where its first byte is about to land. */
static void attach(struct pipe_half *h, struct unix_rights *r) {
    r->at = h->written;
    r->next = NULL;
    if (h->last != NULL) {
        h->last->next = r;
    } else {
        h->first = r;
    }
    h->last = r;
}

/* Every file still queued in a half let go: nobody will read them. */
static void drop_queued(struct pipe_half *h) {
    while (h != NULL && h->first != NULL) {
        struct unix_rights *r = h->first;
        h->first = r->next;
        unix_rights_drop(r);
    }
    if (h != NULL) {
        h->last = NULL;
    }
}

static void forget_arrived(struct unix_sock *u) {
    unix_rights_drop(u->arrived);
    u->arrived = NULL;
}

/* How much of n a receive may read now, as Linux joins a stream's pieces:
 * bytes sent without files run on into the first piece that has some, whose
 * files this receive then takes, and the receive ends with that piece. So
 * no receive holds the files of two messages, and files never arrive
 * before the bytes they were sent with. */
static uint32_t up_to_the_files(struct unix_sock *u, uint32_t n) {
    struct pipe_half *h = u->in;
    struct unix_rights *r = h->first;
    if (r == NULL || r->at - h->taken >= n) {
        return n; /* no files within reach */
    }
    u->arrived = r;
    h->first = r->next;
    h->last = h->first != NULL ? h->last : NULL;
    r->next = NULL;
    return r->end - h->taken < n ? (uint32_t)(r->end - h->taken) : n;
}

struct unix_rights *unix_take_arrived(struct sock *s) {
    struct unix_rights *r = NULL;
    if (s->domain == AF_UNIX && s->proto != NULL) {
        r = un(s)->arrived;
        un(s)->arrived = NULL;
    }
    return r;
}

/* ── the operations ─────────────────────────────────────────────────────── */

static int unix_bind(struct sock *s, struct sock_addr a) {
    if (s->bound) {
        return KERR_INVAL;
    }
    if (a.unix_name == 0) {
        return KERR_INVAL; /* no name: the syscall layer could not intern one */
    }
    {
        struct unix_name_slot *slot = slot_of(a.unix_name);
        if (slot == NULL) {
            return KERR_INVAL; /* an index naming nothing: never indexed blind */
        }
        if (slot->owner != NULL) {
            return EADDRINUSE;
        }
        slot->owner = s;
    }
    s->local = a;
    s->bound = true;
    return KERR_OK;
}

static int unix_listen(struct sock *s, int backlog) {
    if (s->type != SOCK_STREAM) {
        return EOPNOTSUPP;
    }
    if (!s->bound) {
        return KERR_INVAL; /* nothing could reach it: a listener needs a name */
    }
    un(s)->backlog = backlog <= 0 ? 1u : (uint32_t)backlog;
    if (un(s)->backlog > 8u) {
        un(s)->backlog = 8u;
    }
    un(s)->listening = true;
    return KERR_OK;
}

/* Crosses two halves over so each end reads what the other writes. Allocated
 * once per connection and owned by the pair; whichever end is released last
 * frees them, which is why the owner is recorded on both. */
static int pair_them_up(struct sock *a, struct sock *b) {
    struct pipe_half *one = kzalloc(sizeof *one);
    struct pipe_half *two = kzalloc(sizeof *two);
    if (one == NULL || two == NULL) {
        kfree(one);
        kfree(two);
        return KERR_NOMEM;
    }
    un(a)->out = one;
    un(b)->in = one;
    un(b)->out = two;
    un(a)->in = two;
    un(a)->peer = b;
    un(b)->peer = a;
    a->connected = true;
    b->connected = true;
    return KERR_OK;
}

/* The accepted side of a connection: a socket with no name of its own.
 *
 * It is **not** the listener. A listener that handed itself to `accept`
 * could serve one client and would lose its own name on the first close,
 * which is the bug this allocation exists to avoid. */
static struct sock *make_the_other_end(int type) {
    struct sock *s = sock_alloc(AF_UNIX, type);
    if (s == NULL) {
        return NULL;
    }
    if (unix_sock_init(s, type) != KERR_OK) {
        kfree(s);
        return NULL;
    }
    return s;
}

static int unix_connect(struct sock *s, struct sock_addr a) {
    struct sock *listener = owner_of(a.unix_name);
    struct sock *server_end;
    if (s->type == SOCK_DGRAM) {
        /* A datagram socket records where to send and nothing more: there is
         * no handshake, and a connect to a name nobody holds yet is allowed
         * to succeed because the name may be bound before the first send. */
        s->remote = a;
        s->connected = true;
        return KERR_OK;
    }
    if (listener == NULL || !un(listener)->listening) {
        return ECONNREFUSED;
    }
    if (un(listener)->pending_count >= un(listener)->backlog) {
        return ECONNREFUSED; /* the backlog is full, as a listener's queue is */
    }
    server_end = make_the_other_end(s->type);
    if (server_end == NULL) {
        return KERR_NOMEM;
    }
    if (pair_them_up(s, server_end) != KERR_OK) {
        kfree(server_end);
        return KERR_NOMEM;
    }
    server_end->local = listener->local;
    un(listener)->pending[un(listener)->pending_count++] = server_end;
    s->remote = a;
    socket_wake(listener);
    return KERR_OK;
}

static int unix_accept(struct sock *s, struct sock **out, bool nonblock) {
    if (!un(s)->listening) {
        return KERR_INVAL;
    }
    while (un(s)->pending_count == 0) {
        int rc;
        if (nonblock) {
            return KERR_AGAIN;
        }
        rc = sched_wait_on(s, sock_deadline(s, false));
        if (rc == KERR_INTR) {
            return rc;
        }
        if (rc == KERR_TIMEDOUT) {
            return KERR_AGAIN;
        }
    }
    *out = un(s)->pending[0];
    for (uint32_t i = 1; i < un(s)->pending_count; i++) {
        un(s)->pending[i - 1u] = un(s)->pending[i];
    }
    un(s)->pending_count--;
    return KERR_OK;
}

/* Queues one datagram on a socket; NULL when nobody is there. */
static int32_t post_datagram(struct sock *from, struct sock *target, const uint8_t *buf, uint32_t n,
                             struct unix_rights **rights) {
    struct unix_sock *u;
    uint32_t slot;
    if (target == NULL) {
        return ECONNREFUSED;
    }
    if (target->type != SOCK_DGRAM) {
        return ECONNREFUSED; /* a stream socket's name: no queue of datagrams to put one in (Linux says the same) */
    }
    if (n > DGRAM_BYTES) {
        return EMSGSIZE; /* a datagram is not split: that would make it a stream */
    }
    u = un(target);
    if (u->queue_count == DGRAM_QUEUE) {
        /* **Dropped, not blocked.** A full datagram queue on Linux blocks a
         * unix sender, but blocking here would let one unresponsive reader
         * stop a writer for ever with no deadline — the one case this
         * kernel's scheduler cannot wake. Reported as EAGAIN so a caller
         * retries rather than believing it was sent. */
        return KERR_AGAIN;
    }
    slot = (u->queue_head + u->queue_count) % DGRAM_QUEUE;
    memcpy(u->queue[slot].data, buf, n);
    u->queue[slot].len = n;
    u->queue[slot].from = from->bound ? from->local.unix_name : 0u;
    u->queue[slot].rights = *rights; /* the datagram's now */
    *rights = NULL;
    u->queue_count++;
    socket_wake(target);
    return (int32_t)n;
}

/* Bytes into the peer's half as far as it has room; a message's files are
 * queued where the first of its bytes lands (never without one: files
 * travel with a byte, or the receive that takes them could not be told). */
static uint32_t write_some(struct unix_sock *u, const uint8_t *buf, uint32_t n, struct unix_rights **rights) {
    struct unix_rights *with = *rights != NULL && n != 0 && u->out->count < STREAM_BYTES ? *rights : NULL;
    uint32_t took;
    if (with != NULL) {
        attach(u->out, with);
        *rights = NULL;
    }
    took = half_write(u->out, buf, n);
    if (with != NULL) {
        with->end = u->out->written;
    }
    return took;
}

/* A writer with no room waits for the reader, unless it said it will not:
 * KERR_OK to try again, or what the send answers instead. */
static int wait_for_room(struct sock *s, bool nonblock) {
    int rc;
    if (nonblock) {
        return KERR_AGAIN;
    }
    rc = sched_wait_on(s, sock_deadline(s, true));
    if (rc == KERR_INTR) {
        return rc;
    }
    return rc == KERR_TIMEDOUT ? KERR_AGAIN : KERR_OK;
}

static int32_t stream_send(struct sock *s, const uint8_t *buf, uint32_t n, struct unix_rights **rights,
                           bool nonblock) {
    struct unix_sock *u = un(s);
    uint32_t done = 0;
    if (!s->connected || u->out == NULL) {
        return ENOTCONN;
    }
    while (done < n) {
        uint32_t took;
        int rc;
        if (u->peer == NULL || u->out->shut) {
            /* The reader has gone. The first such write is an error rather
             * than a short count, which is what a caller can act on. */
            return done > 0 ? (int32_t)done : EPIPE;
        }
        took = write_some(u, buf + done, n - done, rights);
        done += took;
        if (took > 0) {
            socket_wake(u->peer);
        }
        rc = done < n ? wait_for_room(s, nonblock) : KERR_OK;
        if (rc != KERR_OK) {
            return done > 0 ? (int32_t)done : rc;
        }
    }
    return (int32_t)done;
}

/* One send, with the files that go with it (taken when they were queued;
 * left in *rights when the send did not take them). */
static int32_t send_any(struct sock *s, const void *buf, uint32_t n, const struct sock_addr *to,
                        struct unix_rights **rights, bool nonblock) {
    struct unix_sock *u = un(s);
    if (s->type == SOCK_DGRAM) {
        struct sock_addr dst = to != NULL ? *to : s->remote;
        if (dst.unix_name == 0 && !u->paired) {
            return EDESTADDRREQ;
        }
        return post_datagram(s, dst.unix_name == 0 ? u->peer : owner_of(dst.unix_name), buf, n, rights);
    }
    return stream_send(s, buf, n, rights, nonblock);
}

/* Whether a send on s returns rather than waits when there is no room. */
static bool wont_wait(const struct sock *s) {
    return s->file != NULL && (s->file->flags & O_NONBLOCK) != 0;
}

static int32_t unix_send(struct sock *s, const void *buf, uint32_t n, const struct sock_addr *to) {
    struct unix_rights *none = NULL;
    return send_any(s, buf, n, to, &none, wont_wait(s));
}

int32_t unix_send_rights(struct sock *s, const void *buf, uint32_t n, const struct sock_addr *to,
                         struct unix_rights *rights, bool dontwait) {
    int32_t r = send_any(s, buf, n, to, &rights, dontwait || wont_wait(s));
    unix_rights_drop(rights); /* what the send did not take goes nowhere */
    return r;
}

/* Hands back one queued datagram. */
static int32_t take_datagram(struct sock *s, uint8_t *buf, uint32_t n, struct sock_addr *from) {
    struct unix_sock *u = un(s);
    struct dgram *d = &u->queue[u->queue_head];
    uint32_t take = n < d->len ? n : d->len;
    memcpy(buf, d->data, take);
    if (from != NULL) {
        *from = (struct sock_addr){.unix_name = d->from};
    }
    u->arrived = d->rights;
    d->rights = NULL;
    /* **The whole datagram is consumed even when the buffer was short**,
     * which is what a message socket does: the remainder is discarded rather
     * than left to appear as the next message. */
    u->queue_head = (u->queue_head + 1u) % DGRAM_QUEUE;
    u->queue_count--;
    return (int32_t)take;
}

static int32_t unix_recv(struct sock *s, void *buf, uint32_t n, struct sock_addr *from, uint32_t flags,
                         bool nonblock) {
    struct unix_sock *u = un(s);
    nonblock = nonblock || (flags & MSG_DONTWAIT) != 0;
    forget_arrived(u); /* files of the last receive that no recvmsg took */
    if (s->type == SOCK_DGRAM) {
        while (u->queue_count == 0) {
            int rc;
            if (nonblock) {
                return KERR_AGAIN;
            }
            rc = sched_wait_on(s, sock_deadline(s, false));
            if (rc == KERR_INTR) {
                return rc;
            }
            if (rc == KERR_TIMEDOUT) {
                return KERR_AGAIN;
            }
        }
        return take_datagram(s, buf, n, from);
    }
    if (u->in == NULL) {
        return ENOTCONN;
    }
    while (u->in->count == 0) {
        int rc;
        /* **Drained first, then end of file.** The order of these two tests
         * is the half-close: a peer that wrote and closed leaves bytes in
         * the ring, and reporting end of file while they are unread would
         * lose the last of every conversation. */
        if (u->in->shut) {
            return 0;
        }
        if (nonblock) {
            return KERR_AGAIN;
        }
        rc = sched_wait_on(s, sock_deadline(s, false));
        if (rc == KERR_INTR) {
            return rc;
        }
        if (rc == KERR_TIMEDOUT) {
            return KERR_AGAIN;
        }
    }
    {
        int32_t got = (int32_t)half_read(u->in, buf, up_to_the_files(u, n));
        if (u->peer != NULL) {
            socket_wake(u->peer); /* room freed: a blocked writer may continue */
        }
        return got;
    }
}

static uint32_t unix_poll(struct sock *s) {
    struct unix_sock *u = un(s);
    uint32_t ready = 0;
    if (s->type == SOCK_DGRAM) {
        return (u->queue_count > 0 ? EPOLLIN : 0u) | EPOLLOUT;
    }
    if (un(s)->listening) {
        /* A listener is readable when it has something to accept, which is
         * what `epoll` on a server socket is waiting for. */
        return u->pending_count > 0 ? EPOLLIN : 0u;
    }
    if (u->in != NULL && (u->in->count > 0 || u->in->shut)) {
        /* Shut counts as readable: the read that follows returns 0, and a
         * poll that said otherwise would spin a program for ever at end of
         * file. */
        ready |= EPOLLIN;
    }
    if (u->out != NULL && !u->out->shut && u->out->count < STREAM_BYTES) {
        ready |= EPOLLOUT;
    }
    return ready;
}

static int unix_shutdown(struct sock *s, int how) {
    struct unix_sock *u = un(s);
    if (!s->connected) {
        return ENOTCONN;
    }
    /* `how` is 0 read, 1 write, 2 both. Shutting the *write* side marks the
     * half the peer reads, which is the end the peer will see. */
    if (how != 0 && u->out != NULL) {
        u->out->shut = true;
    }
    if (how != 1 && u->in != NULL) {
        u->in->shut = true;
    }
    if (u->peer != NULL) {
        socket_wake(u->peer);
    }
    return KERR_OK;
}

/* The files in flight to a socket that is closing: nobody will take them. */
static void drop_files_in_flight(struct unix_sock *u) {
    forget_arrived(u);
    drop_queued(u->in);
    for (uint32_t i = 0; u->queue != NULL && i < DGRAM_QUEUE; i++) {
        unix_rights_drop(u->queue[i].rights);
        u->queue[i].rights = NULL;
    }
}

/* ── sockets nothing can reach ──────────────────────────────────────────────
 *
 * A socket's descriptor sent into a socket and never received keeps the
 * sent socket open. When the only references left to a socket are such
 * files in flight, and every socket they wait in is in the same state,
 * nothing can ever receive them: a socket sent into its own pair and then
 * closed is the shortest such ring. They are found as Linux finds them:
 * count, for each socket, the references that are files in flight; a socket
 * with a reference beyond those is reachable, and so is every socket that
 * waits in a reachable one's queue; the rest are let go. It runs when a user
 * meets the limit on files in flight (unix_rights.c), under the kernel lock
 * like every other step here. */

static void unlist(struct unix_sock *u) {
    if (u->before != NULL) {
        u->before->after = u->after;
    } else if (every == u) {
        every = u->after;
    }
    if (u->after != NULL) {
        u->after->before = u->before;
    }
    u->before = u->after = NULL;
}

/* The unix socket a file in flight is, or NULL for any other file. */
static struct unix_sock *socket_in_flight(struct file *f) {
    struct sock *s = socket_of(f);
    return s != NULL && s->domain == AF_UNIX ? s->proto : NULL;
}

/* What `visit` is to be told of: each unix socket in one message's files. */
static void each_socket_of(struct unix_rights *r, void (*visit)(struct unix_sock *, bool *), bool *changed) {
    for (; r != NULL; r = r->next) {
        for (uint32_t i = 0; i < r->count; i++) {
            struct unix_sock *t = socket_in_flight(r->file[i]);
            if (t != NULL) {
                visit(t, changed);
            }
        }
    }
}

/* Every unix socket waiting to be received from u. */
static void each_socket_waiting_in(struct unix_sock *u, void (*visit)(struct unix_sock *, bool *), bool *changed) {
    each_socket_of(u->arrived, visit, changed);
    each_socket_of(u->in != NULL ? u->in->first : NULL, visit, changed);
    for (uint32_t i = 0; u->queue != NULL && i < DGRAM_QUEUE; i++) {
        each_socket_of(u->queue[i].rights, visit, changed);
    }
}

static void count_it(struct unix_sock *t, bool *changed) {
    (void)changed;
    t->held_in_flight++;
}

static void reach_it(struct unix_sock *t, bool *changed) {
    *changed = *changed || !t->reachable;
    t->reachable = true;
}

/* The marks set: a socket is reachable when something other than files in
 * flight holds its file (or it has none yet: a connection not accepted),
 * and then so is whatever waits in a reachable socket, to any depth. */
static void mark_the_reachable(void) {
    bool changed = true;
    for (struct unix_sock *u = every; u != NULL; u = u->after) {
        u->held_in_flight = 0;
    }
    for (struct unix_sock *u = every; u != NULL; u = u->after) {
        each_socket_waiting_in(u, count_it, &changed);
    }
    for (struct unix_sock *u = every; u != NULL; u = u->after) {
        u->reachable = u->self->file == NULL || u->self->file->refs > u->held_in_flight;
    }
    while (changed) {
        changed = false;
        for (struct unix_sock *u = every; u != NULL; u = u->after) {
            if (u->reachable) {
                each_socket_waiting_in(u, reach_it, &changed);
            }
        }
    }
}

/* One message's files moved from where they wait onto the doomed chain. */
static void doom(struct unix_rights **from, struct unix_rights **doomed) {
    while (*from != NULL) {
        struct unix_rights *r = *from;
        *from = r->next;
        r->next = *doomed;
        *doomed = r;
    }
}

void unix_collect_unreachable(void) {
    struct unix_rights *doomed = NULL;
    mark_the_reachable();
    for (struct unix_sock *u = every; u != NULL; u = u->after) {
        if (u->reachable) {
            continue;
        }
        doom(&u->arrived, &doomed);
        if (u->in != NULL) {
            doom(&u->in->first, &doomed);
            u->in->last = NULL;
        }
        for (uint32_t i = 0; u->queue != NULL && i < DGRAM_QUEUE; i++) {
            doom(&u->queue[i].rights, &doomed);
        }
    }
    while (doomed != NULL) { /* only now: letting a file go may close sockets, and the list with them */
        struct unix_rights *r = doomed;
        doomed = r->next;
        unix_rights_drop(r);
    }
}

static void unix_release(struct sock *s) {
    struct unix_sock *u = un(s);
    if (s->bound) {
        unix_name_release(s->local.unix_name);
    }
    unlist(u);
    drop_files_in_flight(u);
    /* **The peer learns at once.** Marking the half it reads and waking it is
     * what turns a close into an end of file rather than a silence the peer
     * discovers on a timeout it may not have set. */
    if (u->peer != NULL) {
        struct unix_sock *p = un(u->peer);
        if (p->in != NULL) {
            p->in->shut = true;
        }
        p->peer = NULL;
        socket_wake(u->peer);
        /* The halves belong to the pair, and the peer is still reading one
         * of them, so they are freed by whichever end goes last. */
    } else {
        drop_queued(u->out);
        kfree(u->in);
        kfree(u->out);
    }
    /* A listener still holding unaccepted connections must not leave them
     * believing they are connected: each is released, which tells its
     * client. */
    for (uint32_t i = 0; i < u->pending_count; i++) {
        struct sock *waiting = u->pending[i];
        waiting->ops->release(waiting);
        kfree(waiting);
    }
    kfree(u->queue);
    kfree(u);
    s->proto = NULL;
}

static const struct sock_ops unix_ops = {
    .bind = unix_bind,
    .connect = unix_connect,
    .send = unix_send,
    .recv = unix_recv,
    .poll = unix_poll,
    .listen = unix_listen,
    .accept = unix_accept,
    .shutdown = unix_shutdown,
    .release = unix_release,
};

int unix_sock_pair(struct sock *a, struct sock *b) {
    if (a->type == SOCK_STREAM) {
        return pair_them_up(a, b);
    }
    un(a)->peer = b;
    un(b)->peer = a;
    un(a)->paired = un(b)->paired = true;
    a->connected = b->connected = true;
    return KERR_OK;
}

int unix_sock_init(struct sock *s, int type) {
    struct unix_sock *u;
    if (type != SOCK_STREAM && type != SOCK_DGRAM) {
        return EPROTONOSUPPORT;
    }
    u = kzalloc(sizeof *u);
    if (u == NULL) {
        return KERR_NOMEM;
    }
    if (type == SOCK_DGRAM) {
        u->queue = kzalloc(sizeof *u->queue * DGRAM_QUEUE);
        if (u->queue == NULL) {
            kfree(u);
            return KERR_NOMEM;
        }
    }
    u->self = s;
    u->after = every;
    if (every != NULL) {
        every->before = u;
    }
    every = u;
    s->proto = u;
    s->ops = &unix_ops;
    return KERR_OK;
}
