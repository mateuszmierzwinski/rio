/* socket — BSD sockets over the kernel's network stack, for Go's net package.
 *
 * A socket is a file whose ops forward to a per-protocol table
 * (struct sock_ops): UDP (sock_udp.c) and TCP (sock_tcp.c), in AF_INET or
 * AF_INET6.
 *
 * **An AF_INET6 socket is dual-stack**: an IPv4 peer is an IPv4-mapped
 * address (::ffff:a.b.c.d) and travels as IPv4, unless IPV6_V6ONLY is set.
 * That is not optional — once socket(AF_INET6) succeeds, Go listens on
 * every wildcard address with one AF_INET6 socket, so every IPv4 server
 * this kernel runs goes through the mapping. Blocking calls sleep on the socket and wake on arrival,
 * a signal, or never (no SO_RCVTIMEO); non-blocking ones return EAGAIN and
 * readiness reaches epoll through vfs_poll_notify. */
#ifndef MINIKERN_KERNEL_SOCKET_H
#define MINIKERN_KERNEL_SOCKET_H

#include <stdbool.h>
#include <stdint.h>

#include "core/net/net.h"

/* **AF_UNIX, which addresses a name rather than a host.** The name is
 * interned in a kernel-side table and `sock_addr.unix_name` carries its
 * index, so the one `sock_ops` interface serves all three protocols and
 * neither UDP nor TCP has to learn what a path is. */
/* `SOCK_RAW` exists only for netlink here: every netlink caller asks for it
 * and nothing else in this kernel offers a raw socket. */
#define SOCK_RAW      3

#define AF_UNIX       1
#define AF_INET       2
#define AF_INET6      10
#define SOCK_STREAM   1
#define SOCK_DGRAM    2
#define SOCK_TYPE_MASK 0xf
#define SOCK_NONBLOCK 04000
#define SOCK_CLOEXEC  02000000
#define MSG_PEEK      0x2u
#define MSG_DONTWAIT  0x40u
#define EAFNOSUPPORT  (-97)
#define EADDRINUSE    (-98)
#define EADDRNOTAVAIL (-99)
#define ENETUNREACH   (-101)
#define ECONNRESET    (-104)
#define EISCONN       (-106)
#define ENOTCONN      (-107)
#define ECONNREFUSED  (-111)
#define EINPROGRESS   (-115)
#define EALREADY      (-114)
#define EPIPE         (-32)
#define ENOTSOCK      (-88)
#define EDESTADDRREQ  (-89)
#define EMSGSIZE      (-90)
#define EPROTONOSUPPORT (-93)
#define EOPNOTSUPP    (-95)
#define ENOPROTOOPT   (-92)
#define EPROTO        (-71)
#define ENOBUFS       (-105)
#define ENODEV        (-19)

struct sock;
struct file;
struct tcp_conn;

/* An endpoint: address and port, host order. */
struct sock_addr {
    ip4_t ip;
    uint16_t port;
    /* **An IPv6 peer**: `v6` set and `ip6` its address, `ip` 0. An IPv4
     * peer of an AF_INET6 socket is not this — the mapping is undone at the
     * syscall boundary, so the protocols below only ever see an IPv4
     * address or a real IPv6 one. */
    bool v6;
    uint8_t ip6[16];
    /* **AF_UNIX only**: the index of an interned name, one-based so that zero
     * means "not a unix address". Inert for AF_INET, which never sets it, so
     * UDP and TCP are unchanged by its existence. */
    uint16_t unix_name;
};

struct sock_ops {
    int (*bind)(struct sock *s, struct sock_addr a);
    int (*connect)(struct sock *s, struct sock_addr a);
    /* to is NULL for a connected send. Returns bytes sent or -errno. */
    int32_t (*send)(struct sock *s, const void *buf, uint32_t n, const struct sock_addr *to);
    /* Fills *from when not NULL. May sleep unless nonblock. */
    int32_t (*recv)(struct sock *s, void *buf, uint32_t n, struct sock_addr *from, uint32_t flags, bool nonblock);
    uint32_t (*poll)(struct sock *s);
    int (*listen)(struct sock *s, int backlog);
    int (*accept)(struct sock *s, struct sock **out, bool nonblock);
    int (*shutdown)(struct sock *s, int how);
    void (*release)(struct sock *s);
};

struct sock {
    const struct sock_ops *ops;
    /* Which family this socket was created in, so the syscall layer knows
     * whether a `sockaddr` it is handed is a `sockaddr_in` or a
     * `sockaddr_un`. Those are different shapes, and reading one as the
     * other silently produces an address that is nobody's. */
    int domain;
    struct file *file;      /* the open file it belongs to (for readiness) */
    int type;
    struct sock_addr local;
    struct sock_addr remote;
    bool bound;
    bool connected;
    bool listening;         /* listen() succeeded: the `listener` label */
    bool v6only;            /* IPV6_V6ONLY: an AF_INET6 socket refusing IPv4 */
    int error;              /* SO_ERROR: the last asynchronous failure */
    /* SO_RCVTIMEO and SO_SNDTIMEO, in milliseconds, 0 for "wait for ever".
     *
     * Go never sets these — it has its own deadlines — but anything else
     * does, and a receive with no timeout is how a program written in C
     * ends up hung on a socket that will never speak again. */
    uint32_t recv_timeout_ms;
    uint32_t send_timeout_ms;
    /* IP_RECVTTL / IPV6_RECVHOPLIMIT: recvmsg reports the TTL (hop limit) of
     * what it returned as a control message, when the protocol knows it —
     * ping sockets do (rx_ttl_valid), UDP and TCP do not yet. */
    bool recv_ttl;
    bool rx_ttl_valid;
    uint8_t rx_ttl;
    void *proto;            /* the protocol's own state */
    /* The number /proc/net shows in its inode column and /proc/<pid>/ps/sockets
     * lists, so netstat -p can say which process holds the socket. Unique for
     * the kernel's life (a 32-bit count: it would take 4 billion sockets to wrap). */
    uint32_t ino;
};

/* How long a blocking operation on s may wait, as a deadline in monotonic
 * nanoseconds: 0 means for ever, which is what sched_sleep understands. */
uint64_t sock_deadline(const struct sock *s, bool sending);

/* ── AF_UNIX's name table ──────────────────────────────────────────────── */

/* The longest name a unix socket may have, which is `sockaddr_un`'s own
 * limit. An abstract name (one whose first byte is NUL) uses the same room. */
#define UNIX_NAME_MAX 108u
/* How many names may be bound at once. */
#define UNIX_NAMES 16u

/* Interns a name, returning its one-based index, or 0 when the table is full.
 * `create` is false for a lookup, which must not invent a name a listener
 * never bound — a connect to a name nobody holds is ECONNREFUSED, and a
 * table that interned on lookup would hand back a valid index for it. */
uint16_t unix_name_intern(const char *name, uint32_t len, bool create);

/* The name at an index, for reporting an address back to user space. */
const char *unix_name_at(uint16_t index, uint32_t *len);

/* Gives up a name, so that a bound socket's close frees it for rebinding. */
void unix_name_release(uint16_t index);

/* Fits a unix socket to s. */
int unix_sock_init(struct sock *s, int type);

/* Connects two new unix sockets of one type to each other (`socketpair`). */
int unix_sock_pair(struct sock *a, struct sock *b);

struct unix_rights;

/* Lets go the files in flight that wait in unix sockets nothing can reach
 * any more (sock_unix.c, "sockets nothing can reach"). */
void unix_collect_unreachable(void);

/* A send on a unix socket with files in flight (SCM_RIGHTS): `rights` is
 * taken, queued with the message's first byte or its datagram when the send
 * goes, and let go when it does not. `dontwait` is MSG_DONTWAIT: no waiting
 * for room, as for a socket that is O_NONBLOCK. What the socket's own send
 * answers. */
int32_t unix_send_rights(struct sock *s, const void *buf, uint32_t n, const struct sock_addr *to,
                         struct unix_rights *rights, bool dontwait);

/* The files that came with what the last receive on s read, taken from it:
 * the caller installs them or lets them go. NULL for none, and for a socket
 * that is not a unix one. */
struct unix_rights *unix_take_arrived(struct sock *s);

/* Fits a netlink socket to s. */
int netlink_sock_init(struct sock *s, int type, int protocol);

/* A zeroed socket of the family and type, with its inode number; NULL
 * when memory is short. Every socket comes from here, the accepted and
 * paired ones too, so none is listed without a number. */
struct sock *sock_alloc(int domain, int type);

/* The inode number of the socket that owns a TCP connection; 0 for one no
 * socket holds (being accepted, or closing after its socket went). */
uint32_t sock_tcp_ino(const struct tcp_conn *c);

/* Makes a socket file. KERR_OK with *out, or -errno. */
int socket_create(int domain, int type, int protocol, struct file **out);

/* The socket behind f, or NULL when f is not one. */
struct sock *socket_of(struct file *f);

/* A new file around an existing socket (accept). */
struct file *socket_file(struct sock *s, uint32_t flags);

/* Tells everyone waiting on s (blocking callers and epoll) to look again. */
void socket_wake(struct sock *s);

/* Protocol constructors: fill s->ops and s->proto. */
int sock_udp_init(struct sock *s);
/* Multicast on a UDP socket (IP_ADD_MEMBERSHIP and its kin). Joining makes
 * the socket hear the group: EPROTO for a socket that is not UDP,
 * KERR_INVAL for an address that is no group, EADDRINUSE when it is joined
 * already, ENOBUFS when the socket or the interface holds all it can.
 * Leaving a group not joined is EADDRNOTAVAIL. */
int sock_udp_join(struct sock *s, ip4_t group);
int sock_udp_leave(struct sock *s, ip4_t group);
/* The TTL and the loop choice of what the socket sends to a group (1 and
 * on at first). On another kind of socket they have nothing to change. */
int sock_udp_set_group_ttl(struct sock *s, uint32_t ttl);
void sock_udp_set_group_loop(struct sock *s, bool loop);
uint32_t sock_udp_group_ttl(struct sock *s);
bool sock_udp_group_loop(struct sock *s);
/* What /proc/net/udp shows of one bound UDP port. */
struct sock_view {
    struct sock_addr local;
    struct sock_addr remote;
    bool connected;
    bool v6family;     /* an AF_INET6 socket, listed in udp6 */
    uint32_t rx_bytes; /* queued, not yet read */
    uint32_t ino;      /* the socket's inode number */
};

/* The socket behind a UDP port handler, false when the port belongs to the
 * kernel itself (the echo service, the DHCP client). */
bool sock_udp_view(const struct udp_handler *h, struct sock_view *out);

/* Ping sockets: AF_INET, SOCK_DGRAM, IPPROTO_ICMP, and AF_INET6, SOCK_DGRAM,
 * IPPROTO_ICMPV6 (sock_icmp.c). */
int sock_icmp_init(struct sock *s);
int sock_tcp_init(struct sock *s);

/* The interface sockets run on. */
struct netif *socket_netif(void);

#endif
