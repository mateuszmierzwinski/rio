/* sock_icmp — ping sockets, `socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP)`, as
 * Linux has them: how `ping` sends echo requests without a raw socket.
 *
 * The program writes an ICMP echo request, header first, and reads the
 * replies, header first. The socket owns an echo identifier, bound in the
 * stack like a UDP port (`net_icmp_bind`): the stack writes it and the
 * checksum into every request and gives the socket only the replies that
 * carry it. A program can neither answer for another's identifier nor read
 * another's replies. The identifier is random unless bind names one, so an
 * off-path sender cannot guess which replies would be taken.
 *
 * `socket(AF_INET6, SOCK_DGRAM, IPPROTO_ICMPV6)` is the same over IPv6 (echo
 * types 128 and 129), which here reaches the link only. Each family's socket
 * takes its own family's replies; the identifier table is shared.
 *
 * Replies queue in a ring of ICMP_QUEUE slots; a full ring drops the
 * newest, as UDP does. Each keeps the TTL (hop limit) it arrived with,
 * which recvmsg reports under IP_RECVTTL / IPV6_RECVHOPLIMIT. */
#include "core/errno.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/random.h"
#include "kernel/sched.h"
#include "kernel/socket.h"

#define ICMP_QUEUE 8u
#define ID_TRIES 32u /* random identifiers tried before the table is called full */

struct echo {
    struct icmp_origin from;
    uint32_t len;
    uint8_t data[NET_ICMP_MAX];
};

struct icmp_sock {
    struct echo q[ICMP_QUEUE];
    uint32_t head; /* oldest */
    uint32_t count;
    uint32_t dropped;
    uint16_t id; /* 0 until bound */
};

static struct icmp_sock *icmp(struct sock *s) {
    return s->proto;
}

/* Whether a reply came from the connected peer. */
static bool from_peer(const struct sock *s, const struct icmp_origin *from) {
    if (!from->v6) {
        return from->ip == s->remote.ip;
    }
    for (uint32_t i = 0; i < 16u; i++) {
        if (from->ip6[i] != s->remote.ip6[i]) {
            return false;
        }
    }
    return true;
}

/* Interrupt context: queue the reply and wake the socket's waiters. A
 * connected socket takes replies from its peer only. */
static void deliver(void *self, const struct icmp_origin *from, const uint8_t *msg, uint32_t len) {
    struct sock *s = self;
    struct icmp_sock *c = icmp(s);
    struct echo *slot;
    if (from->v6 != (s->domain == AF_INET6) || (s->connected && !from_peer(s, from))) {
        return; /* the other family's socket, or not its peer */
    }
    if (c->count == ICMP_QUEUE || len > NET_ICMP_MAX) {
        c->dropped++;
        return;
    }
    slot = &c->q[(c->head + c->count++) % ICMP_QUEUE];
    slot->from = *from;
    slot->len = len;
    for (uint32_t i = 0; i < len; i++) {
        slot->data[i] = msg[i];
    }
    socket_wake(s);
}

/* A random nonzero identifier. */
static uint16_t random_id(void) {
    uint16_t id = 0;
    while (id == 0) {
        random_fill(&id, sizeof id);
    }
    return id;
}

/* Binds the identifier: the port of a, as Linux takes it, or a random free
 * one for 0. */
static int icmp_bind(struct sock *s, struct sock_addr a) {
    struct netif *nif = socket_netif();
    struct icmp_handler h = {.receive = deliver, .self = s};
    int rc = KERR_EXIST;
    if (icmp(s)->id != 0 || (a.v6 && s->domain != AF_INET6) || (s->domain == AF_INET6 && a.ip != 0)) {
        return KERR_INVAL;
    }
    if ((a.v6 && !net_ip6_is_local(nif, a.ip6)) || (!a.v6 && a.ip != 0 && !net_is_local(nif, a.ip))) {
        return EADDRNOTAVAIL;
    }
    if (a.port != 0) {
        rc = net_icmp_bind(nif, a.port, &h);
    }
    for (uint32_t i = 0; a.port == 0 && rc == KERR_EXIST && i < ID_TRIES; i++) {
        a.port = random_id();
        rc = net_icmp_bind(nif, a.port, &h);
        a.port = rc == KERR_OK ? a.port : 0u;
    }
    if (rc != KERR_OK) {
        return rc == KERR_EXIST ? EADDRINUSE : rc == KERR_NOMEM ? KERR_AGAIN : rc;
    }
    icmp(s)->id = a.port;
    s->local = a;
    s->bound = true;
    return KERR_OK;
}

static int autobind(struct sock *s) {
    return s->bound ? KERR_OK : icmp_bind(s, (struct sock_addr){0});
}

/* Whether a is an address this socket's family pings: IPv6 for an AF_INET6
 * socket (an IPv4-mapped one is not), IPv4 for an AF_INET one. */
static bool family_matches(const struct sock *s, const struct sock_addr *a) {
    return a->v6 == (s->domain == AF_INET6);
}

static int icmp_connect(struct sock *s, struct sock_addr a) {
    int rc = family_matches(s, &a) ? autobind(s) : EAFNOSUPPORT;
    if (rc == KERR_OK) {
        s->remote = a;
        s->connected = a.v6 || a.ip != 0;
    }
    return rc;
}

static int32_t icmp_send(struct sock *s, const void *buf, uint32_t n, const struct sock_addr *to) {
    const struct sock_addr *dst = to != NULL ? to : (s->connected ? &s->remote : NULL);
    struct netif *nif = socket_netif();
    int rc;
    if (dst == NULL) {
        return EDESTADDRREQ;
    }
    if (!family_matches(s, dst)) {
        return EAFNOSUPPORT;
    }
    if (n > (dst->v6 ? NET_L4_MAX6 : NET_ICMP_MAX)) {
        return EMSGSIZE;
    }
    if (!dst->v6 && !net_has_address(nif) && (dst->ip >> 24) != 127u) {
        return ENETUNREACH;
    }
    rc = autobind(s);
    if (rc == KERR_OK) {
        rc = dst->v6 ? net_icmp6_echo(nif, dst->ip6, icmp(s)->id, buf, n)
                     : net_icmp_echo(nif, dst->ip, icmp(s)->id, buf, n);
    }
    return rc == KERR_OK || rc == KERR_AGAIN ? (int32_t)n : rc; /* AGAIN: held for ARP, sent soon */
}

/* Waits for a reply; KERR_OK when one is queued. */
static int wait_reply(struct sock *s, bool nonblock) {
    while (icmp(s)->count == 0) {
        int rc;
        if (nonblock) {
            return KERR_AGAIN;
        }
        rc = sched_wait_on(s, sock_deadline(s, false));
        if (rc == KERR_INTR) {
            return rc;
        }
        if (rc == KERR_TIMEDOUT) {
            return KERR_AGAIN; /* what a timed-out socket says, as on Linux */
        }
    }
    return KERR_OK;
}

/* A reply's sender as a socket address. */
static struct sock_addr origin_addr(const struct icmp_origin *o) {
    struct sock_addr a = {.ip = o->ip, .v6 = o->v6};
    for (uint32_t i = 0; o->v6 && i < 16u; i++) {
        a.ip6[i] = o->ip6[i];
    }
    return a;
}

static int32_t icmp_recv(struct sock *s, void *buf, uint32_t n, struct sock_addr *from, uint32_t flags,
                         bool nonblock) {
    struct icmp_sock *c = icmp(s);
    struct echo *e;
    uint32_t take;
    int rc = wait_reply(s, nonblock || (flags & MSG_DONTWAIT));
    if (rc != KERR_OK) {
        return rc;
    }
    e = &c->q[c->head];
    take = e->len < n ? e->len : n; /* the rest of a longer reply is lost, as for any datagram */
    for (uint32_t i = 0; i < take; i++) {
        ((uint8_t *)buf)[i] = e->data[i];
    }
    if (from != NULL) {
        *from = origin_addr(&e->from);
    }
    s->rx_ttl = e->from.ttl;
    s->rx_ttl_valid = true;
    if ((flags & MSG_PEEK) == 0) {
        c->head = (c->head + 1u) % ICMP_QUEUE;
        c->count--;
    }
    return (int32_t)take;
}

static uint32_t icmp_poll(struct sock *s) {
    return EPOLLOUT | (icmp(s)->count > 0 ? EPOLLIN : 0u);
}

static int icmp_listen(struct sock *s, int backlog) {
    (void)s;
    (void)backlog;
    return EOPNOTSUPP;
}

static int icmp_accept(struct sock *s, struct sock **out, bool nonblock) {
    (void)s;
    (void)out;
    (void)nonblock;
    return EOPNOTSUPP;
}

static int icmp_shutdown(struct sock *s, int how) {
    (void)how;
    return s->connected ? KERR_OK : ENOTCONN;
}

static void icmp_release(struct sock *s) {
    if (icmp(s)->id != 0) {
        net_icmp_unbind(socket_netif(), icmp(s)->id);
    }
    kfree(s->proto);
}

static const struct sock_ops icmp_ops = {
    .bind = icmp_bind, .connect = icmp_connect, .send = icmp_send, .recv = icmp_recv, .poll = icmp_poll,
    .listen = icmp_listen, .accept = icmp_accept, .shutdown = icmp_shutdown, .release = icmp_release,
};

int sock_icmp_init(struct sock *s) {
    s->proto = kzalloc(sizeof(struct icmp_sock));
    if (s->proto == NULL) {
        return KERR_NOMEM;
    }
    s->ops = &icmp_ops;
    return KERR_OK;
}
