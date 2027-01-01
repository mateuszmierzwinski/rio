/* net — minikern's IPv4 stack: Ethernet II, ARP, IPv4, ICMP echo, UDP and
 * a DHCP client, for one interface. Pure: it sees frames through a
 * netdev_port and time through net_tick, so the whole stack is host-tested
 * with crafted and hostile frames.
 *
 * Policy, chosen for a network that is not trusted:
 *  - every length and offset in a received frame is checked against the
 *    frame before it is read; anything malformed is counted and dropped;
 *  - IPv4 fragments are dropped (nothing we speak needs them);
 *  - ARP learns only answers to requests it sent, or refreshes entries it
 *    already holds, so an unsolicited reply cannot redirect our traffic;
 *  - ICMP echo replies are rate-limited (a token bucket);
 *  - multicast is heard only for groups joined here, and only as UDP or
 *    IGMP; IGMP reports go out from the tick, so queries cannot flood them;
 *  - DHCP options are parsed with bounds and an option-length check. */
#ifndef MINIKERN_CORE_NET_NET_H
#define MINIKERN_CORE_NET_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/ports.h"

#define ETH_ALEN       6u
#define ETH_HLEN       14u
#define ETH_MTU        1500u
#define ETH_FRAME_MAX  (ETH_HLEN + ETH_MTU)
#define NET_ARP_ENTRIES 8u
#define NET_ND_ENTRIES  8u   /* IPv6 neighbours remembered (net_ipv6.c) */
/* Routes beyond the interface's own subnet and the default gateway, which are
 * rules rather than entries and are not stored here. */
#define NET_ROUTES 8u
#define NET_NAME_LEN 8u  /* an interface's name with its ending zero */
/* Returned by `net_route_lookup` for "no route matched", distinct from the
 * zero-length prefix a matched default route has. */
#define NET_ROUTE_NONE 0xffffffffu

#define NET_UDP_PORTS   32u
#define NET_EPHEMERAL_LO 49152u  /* IANA dynamic ports: where autobind looks */
#define NET_LOOP_QUEUE  8u   /* locally addressed packets waiting to be delivered */
#define NET_IP_PROTOS   2u   /* IP protocols registered beyond ICMP and UDP */
#define NET_ICMP_BURST  32u  /* echo replies allowed in a burst, refilled 32/s */
#define NET_ICMP_IDS    16u  /* echo identifiers programs hold (ping sockets) */
#define NET_GROUPS      8u   /* multicast groups joined at once (net_group.c) */

/* IPv4 addresses are host-order integers: 10.0.2.15 is 0x0a00020f. */
typedef uint32_t ip4_t;

#define IP4(a, b, c, d) (((ip4_t)(a) << 24) | ((ip4_t)(b) << 16) | ((ip4_t)(c) << 8) | (ip4_t)(d))
#define IP4_BROADCAST 0xffffffffu
#define IP4_ALL_HOSTS IP4(224, 0, 0, 1)
#define IP_DEFAULT_TTL 64u
#define IP_GROUP_TTL   1u    /* a multicast datagram stays on the link unless told otherwise */

/* 224.0.0.0/4. */
static inline bool ip4_is_multicast(ip4_t a) {
    return (a >> 28) == 0xeu;
}

struct netif;

/* A received UDP datagram, pointing into the frame. **Over IPv6, `src6`
 * and `dst6` point at the header's 16-byte addresses and `src`/`dst` are
 * 0**; over IPv4 both pointers are NULL, so a handler that never heard of
 * IPv6 sees exactly what it saw before. */
struct udp_datagram {
    ip4_t src;
    ip4_t dst;
    uint16_t sport;
    uint16_t dport;
    const uint8_t *data;
    uint32_t len;
    const uint8_t *src6;
    const uint8_t *dst6;
};

/* What an IP protocol above the network layer does with a packet: the
 * payload after the IPv4 header, already checked for length and checksum.
 * TCP registers itself this way (ICMP and UDP are built in). */
struct ip_handler {
    void (*input)(void *self, struct netif *nif, ip4_t src, ip4_t dst, const uint8_t *p, uint32_t len);
    void *self;
    /* The same over IPv6, with the header's 16-byte addresses; NULL for a
     * protocol that only runs over IPv4, whose packets then go uncounted
     * as not ours. */
    void (*input6)(void *self, struct netif *nif, const uint8_t *src, const uint8_t *dst, const uint8_t *p,
                   uint32_t len);
};

/* What one bound UDP port does with a datagram. */
struct udp_handler {
    void (*receive)(void *self, struct netif *nif, const struct udp_datagram *d);
    void *self;
};

/* Where an echo reply came from: an IPv4 sender (`ip`) or, with `v6` set,
 * an IPv6 one (`ip6`), and the TTL or hop limit it arrived with, which is
 * what ping prints as `ttl=`. */
struct icmp_origin {
    bool v6;
    ip4_t ip;
    uint8_t ip6[16];
    uint8_t ttl;
};

/* Who takes the echo replies carrying one identifier: a ping socket. msg is
 * the ICMP or ICMPv6 message, header first, len bytes. Both families share
 * the identifier table, so one identifier is one socket's whichever way the
 * reply came. */
struct icmp_handler {
    void (*receive)(void *self, const struct icmp_origin *from, const uint8_t *msg, uint32_t len);
    void *self;
};

/* What the stack tells its owner. */
struct net_events {
    void (*dhcp_bound)(void *self, const struct netif *nif);
    void (*echo_reply)(void *self, ip4_t from, uint16_t seq);
    void *self;
};

/* One route: a destination prefix and where to send what it covers. A
 * gateway of zero means the prefix is on-link, so the destination is its own
 * next hop — the same thing the interface's own subnet means. */
struct route {
    ip4_t dst;
    ip4_t mask;
    ip4_t gateway;
    bool used;
};

/* A multicast group joined on the interface: how many sockets hold it, and
 * when its next IGMP report is due (0: none). A free slot's ip is 0. */
struct net_group {
    ip4_t ip;
    uint32_t holders;
    uint64_t report_at_ms;
};

struct arp_entry {
    ip4_t ip;
    uint8_t mac[ETH_ALEN];
    uint64_t learned_ms;
    bool valid;
    bool requested;  /* we asked: a reply for this ip will be accepted */
};

/* A lease of 0xffffffff seconds is "for ever" by convention, and is not
 * renewed: there is nothing to renew it before. */
#define DHCP_LEASE_FOREVER 0xffffffffu

enum dhcp_state {
    DHCP_OFF = 0,
    DHCP_SELECTING,  /* DISCOVER sent, waiting for an OFFER */
    DHCP_REQUESTING, /* REQUEST sent, waiting for an ACK */
    DHCP_BOUND,
    /* A lease is a loan with a term, and these are the two halves of
     * paying attention to it: at T1 — half the lease — the client asks the
     * server that granted it to extend it, and at T2 — seven eighths — it
     * stops being particular and asks anyone. Without either, the address
     * stops being ours while we go on using it, which is a conflict that
     * appears as someone else's traffic arriving (RFC 2131 §4.4.5). */
    DHCP_RENEWING,  /* T1 has passed: asking the server we have, directly */
    DHCP_REBINDING, /* T2 has passed: asking any server, by broadcast */
};

struct dhcp_client {
    enum dhcp_state state;
    uint32_t xid;
    ip4_t offered;
    ip4_t server;
    uint64_t next_send_ms;
    uint32_t tries;
    uint64_t renew_at_ms;  /* T1: half the lease */
    uint64_t rebind_at_ms; /* T2: seven eighths of it */
    uint64_t expiry_ms;    /* when the address stops being ours */
};

/* Why frames were dropped: each is a test assertion and a log line. */
/* An IPv6 neighbour: an address and the link-layer address it answered
 * with. `mac_known` false is a solicitation sent and not yet answered. */
struct nd_entry {
    uint8_t ip[16];
    uint8_t mac[ETH_ALEN];
    bool used;
    bool mac_known;
};

struct net_stats {
    uint32_t rx_frames;
    uint32_t tx_frames;
    /* Bytes in those frames, Ethernet header included and FCS not, as
     * Linux's interface counters (`/proc/net/dev`, ifconfig) count them. */
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    /* Packets to this host's own addresses, which never reach the wire: the
     * loopback's counters (it transmits and receives each once). */
    uint32_t lo_packets;
    uint64_t lo_bytes;
    uint32_t drop_malformed;
    uint32_t drop_checksum;
    uint32_t drop_fragment;
    uint32_t drop_not_ours;
    uint32_t drop_arp_unsolicited;
    uint32_t drop_rate_limited;
    uint32_t drop_no_port;
    uint32_t drop_loop_full;
    uint32_t rx_ip6;       /* IPv6 packets taken in */
    uint32_t drop_ip6_nd;  /* neighbour discovery refused (hop limit, options) */
};

struct net_share;
struct net_filter;
struct net_dhcpd;

#define NET_HELD 4u /* packets an interface keeps while it asks for a neighbour's hardware address */

struct netif {
    /* **Several links, one set of sockets** (plan K11.1). Each card is an
     * interface of its own: its device, its hardware address, its IPv4
     * address, its neighbours, its DHCP conversation. What programs hold
     * (UDP ports, echo identifiers, the protocols registered, the local
     * queue) is kept once, in the first interface, which every other one
     * names as its `stack`. The first names itself. */
    struct netif *stack;
    struct netif *link_next; /* the next interface of the same stack, in the order they came */
    char name[NET_NAME_LEN]; /* "eth0", "eth1": for the log and for programs */
    /* Which interface is preferred when several reach a destination equally
     * well: the lower number wins (a wire below Wi-Fi). Whoever owns the
     * interfaces sets it; 0 everywhere leaves the choice to the caller's. */
    uint32_t metric;
    /* Its device has no link now (a pulled cable, a network left): nothing
     * leaves by it, whatever address it still holds. */
    bool no_carrier;
    /* An interface whose computers reach the world through this host
     * (net_share.h); the three below are the stack's and the interface's
     * parts of that, NULL when there is none. */
    bool shares;
    bool gated;                /* a shared interface whose computers pass only once admitted: the welcome page's (plan E4.35) */
    struct net_share *share;   /* the stack's (first interface) */
    struct net_filter *filter; /* the stack's (first interface) */
    struct net_dhcpd *dhcpd;   /* this interface's address giver */
    struct netdev_port dev;
    struct net_events events;
    uint8_t mac[ETH_ALEN];
    ip4_t ip;      /* 0 until DHCP binds */
    ip4_t mask;
    ip4_t gateway;
    ip4_t dns;
    uint32_t lease_s;
    uint64_t now_ms;
    struct arp_entry arp[NET_ARP_ENTRIES];
    uint8_t ip6_link_local[16]; /* fe80::/64 from the MAC (EUI-64), at net_init */
    struct nd_entry nd[NET_ND_ENTRIES];
    uint8_t held6[ETH_MTU];   /* one IPv6 packet waiting for its neighbour */
    uint32_t held6_len;
    uint8_t held6_dst[16];
    struct route route[NET_ROUTES];
    struct dhcp_client dhcp;
    uint16_t udp_port[NET_UDP_PORTS];
    struct udp_handler udp[NET_UDP_PORTS];
    uint16_t icmp_id[NET_ICMP_IDS];
    struct icmp_handler icmp[NET_ICMP_IDS];
    uint8_t ip_proto[NET_IP_PROTOS];
    struct ip_handler ip_handler[NET_IP_PROTOS];
    uint16_t next_ephemeral;
    uint32_t icmp_tokens;
    uint64_t icmp_refill_ms;
    /* IPv4 packets waiting for ARP, the oldest given up for a new one when all are taken. There were
     * one: a resolver that asks for a name's IPv4 and IPv6 addresses at once lost the first question to
     * the second whenever the name server's hardware address was not known yet, and waited five seconds
     * to ask again (2026-12-31: the clock was set that much later after some boots). */
    uint8_t held[NET_HELD][ETH_FRAME_MAX];
    uint32_t held_len[NET_HELD]; /* 0: the place is free */
    ip4_t held_hop[NET_HELD];
    uint32_t held_next;          /* the place the next one takes when none is free */
    struct net_group group[NET_GROUPS];
    uint8_t tx[ETH_FRAME_MAX];
    uint8_t loop[NET_LOOP_QUEUE][ETH_MTU];  /* IP packets to ourselves */
    uint32_t loop_len[NET_LOOP_QUEUE];
    uint32_t loop_head, loop_count;
    uint32_t input_depth;  /* >0 while a frame is being processed */
    struct net_stats stats;
};

int net_route_add(struct netif *nif, ip4_t dst, ip4_t mask, ip4_t gateway);
int net_route_del(struct netif *nif, ip4_t dst, ip4_t mask);
const struct route *net_route_at(const struct netif *nif, uint32_t index);

/* A mask with no holes (255.255.255.0 yes, 255.0.255.0 no). */
bool net_mask_is_contiguous(ip4_t mask);

/* Gives the interface an address by hand (`ifconfig eth0 a.b.c.d`, netlink
 * RTM_NEWADDR), replacing the one it has. The DHCP client stops: an address
 * an administrator set is not one a lease may take back. KERR_INVAL for an
 * address no interface may hold (0, loopback, multicast, broadcast, class E,
 * or the subnet's own network or broadcast address) or a mask with holes.
 * A default gateway the new subnet cannot reach is dropped. */
int net_set_address(struct netif *nif, ip4_t ip, ip4_t mask);

/* Takes the address away (RTM_DELADDR): KERR_NOENT unless ip is the one it
 * has. The default gateway goes with it, and DHCP stays stopped. */
int net_clear_address(struct netif *nif, ip4_t ip);

/* Sets the default gateway, or clears it for 0. KERR_NETUNREACH for one off
 * the interface's subnet (or with no address): it could not be reached. */
int net_set_gateway(struct netif *nif, ip4_t gateway);
ip4_t net_route_lookup(const struct netif *nif, ip4_t dst, uint32_t *found_len);

void net_init(struct netif *nif, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev,
              const struct net_events *events);

/* One more interface for `stack`'s programs: `link` over its own device,
 * with its own hardware address, named `name`. It hears and answers for
 * its own address; a datagram or a segment that arrives on it goes to the
 * same sockets as the first interface's, and what they send leaves by the
 * interface that reaches the destination (`net_way_out`). */
void net_attach(struct netif *stack, struct netif *link, const char *name, const uint8_t mac[ETH_ALEN],
                const struct netdev_port *dev);

/* The interface a packet from `src` (0: not chosen yet) to `dst` leaves
 * by, asked of any interface of the stack:
 *   - a broadcast to everybody, a group's packet and a loopback one stay
 *     on the interface asked;
 *   - a source that is one interface's address leaves by that interface,
 *     so an answer goes back the way the question came;
 *   - otherwise the interface whose route to `dst` is the most specific
 *     (its own subnet, a route in its table, its gateway last); between
 *     equals the lower `metric`, then the one asked, then the earlier one.
 * An interface with no address or no link (`no_carrier`) reaches nothing. */
struct netif *net_way_out(struct netif *nif, ip4_t src, ip4_t dst);

/* Whether any interface of the stack has an IPv4 address. */
bool net_has_address(const struct netif *nif);

/* The interface of the stack whose address `ip` is, or NULL. */
struct netif *net_link_owning(const struct netif *nif, ip4_t ip);

/* The interface moved to another device: its hardware address and its
 * device are the new ones, and what it knew of the old network is
 * forgotten (its address, mask, gateway, resolver and lease, its
 * neighbours, its routes, a packet held for a neighbour, a DHCP
 * conversation). What programs have bound stays: sockets live through a
 * move, though a connection's far end may not be reachable from the new
 * network. The caller asks for an address anew (`dhcp_start`). */
void net_rebind(struct netif *nif, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev);

/* One received frame (without FCS). */
void net_input(struct netif *nif, const uint8_t *frame, uint32_t len);

/* True for 127.0.0.0/8 and, once configured, our own address. */
bool net_is_local(const struct netif *nif, ip4_t ip);

/* An IPv6 address as text (RFC 5952: lowest-case hex, the longest run of
 * zero groups as "::"); `out` holds at least 40 bytes. Returns the length. */
uint32_t ip6_format(const uint8_t a[16], char *out);

/* Time passes: DHCP retransmits, the ICMP bucket refills. */
void net_tick(struct netif *nif, uint64_t now_ms);

/* The earlier of two deadlines, where 0 means "none". */
static inline uint64_t net_sooner(uint64_t a, uint64_t b) {
    return a == 0u ? b : (b == 0u || a < b ? a : b);
}

/* **When `net_tick` next has something to do**, in the stack's
 * milliseconds; 0 when nothing is pending. What lets the kernel stop ticking
 * the stack every 10 ms while it is idle: a DHCP retransmit or a lease step
 * (renew, rebind, expiry), and the ICMP bucket while it is below full. */
uint64_t net_next_deadline_ms(const struct netif *nif);

/* Starts address configuration. */
void dhcp_start(struct netif *nif, uint32_t xid);

/* Binds port to handler. KERR_EXIST, KERR_NOMEM (table full) or KERR_OK. */
int net_udp_bind(struct netif *nif, uint16_t port, const struct udp_handler *h);

/* Registers a handler for one IP protocol number (6 for TCP). KERR_OK,
 * KERR_EXIST or KERR_NOMEM. */
int net_ip_register(struct netif *nif, uint8_t proto, const struct ip_handler *h);

/* Sends a packet of an upper protocol: the payload must already be in the
 * frame's transmit buffer, which net_l4_buffer points at. */
int net_ip_send(struct netif *nif, ip4_t dst, uint8_t proto, uint32_t payload_len);

/* The same with an explicit source address, which must be the one the
 * protocol's checksum was computed over. */
int net_ip_send_from(struct netif *nif, ip4_t src, ip4_t dst, uint8_t proto, uint32_t payload_len);

/* The source address the stack would use to reach dst. */
ip4_t net_source_for(const struct netif *nif, ip4_t dst);

/* Where an upper protocol writes its header and data before sending. */
uint8_t *net_l4_buffer(struct netif *nif);

/* The largest upper-protocol payload one frame carries. */
#define NET_L4_MAX (ETH_MTU - 20u)

/* Releases port (no-op when unbound). */
void net_udp_unbind(struct netif *nif, uint16_t port);

/* A free port in the dynamic range, or 0 when all bindable slots or ports
 * are taken. Picks sequentially from a rotating start. */
uint16_t net_udp_ephemeral(struct netif *nif);

/* **Ping sockets' half of ICMP.** A program's echo identifier is bound like
 * a UDP port, and the replies carrying it go to its handler instead of the
 * `echo_reply` event. KERR_EXIST (taken), KERR_NOMEM (table full), or
 * KERR_OK. Identifier 0 is never bound. */
int net_icmp_bind(struct netif *nif, uint16_t id, const struct icmp_handler *h);

/* Releases an identifier (no-op when unbound). */
void net_icmp_unbind(struct netif *nif, uint16_t id);

/* Sends a program's echo request to dst: msg is the whole ICMP message,
 * len bytes, which must be an echo request (type 8, code 0) of at least
 * its 8-byte header and at most NET_ICMP_MAX. The stack writes the
 * identifier and the checksum, so a program cannot speak for another's
 * identifier. A broadcast destination is refused (KERR_ACCES), as Linux
 * refuses it without -b: one request would draw a reply from every host. */
int net_icmp_echo(struct netif *nif, ip4_t dst, uint16_t id, const uint8_t *msg, uint32_t len);

/* The same over IPv6: msg must be an ICMPv6 echo request (type 128, code 0).
 * Only the link is reachable (net_ip6_send); a multicast destination is
 * refused (KERR_ACCES) for the reason a broadcast one is. */
int net_icmp6_echo(struct netif *nif, const uint8_t dst[16], uint16_t id, const uint8_t *msg, uint32_t len);

/* The largest ICMP message one frame carries. */
#define NET_ICMP_MAX (ETH_MTU - 20u)

/* The largest UDP payload one frame carries (no fragmentation). */
#define NET_UDP_MAX (ETH_MTU - 20u - 8u)

/* Sends a UDP datagram. KERR_OK, KERR_AGAIN (waiting for ARP: the packet is
 * held and sent when the answer comes), KERR_INVAL (too big), or the
 * device's error. */
int net_udp_send(struct netif *nif, ip4_t dst, uint16_t sport, uint16_t dport, const void *data, uint32_t len);

/* Where a datagram goes and how: the source (0: let the stack choose), the
 * TTL, and for a multicast destination whether this host's own members of
 * the group hear it too (`loop`). A TTL of 0 to a group keeps the datagram
 * off the wire. */
struct udp_out {
    ip4_t src;
    ip4_t dst;
    uint16_t sport;
    uint16_t dport;
    uint8_t ttl;
    bool loop;
};

/* Sends a UDP datagram as `o` says. To a group it goes to the group's MAC
 * with no ARP. Returns what net_udp_send does. */
int net_udp_send_as(struct netif *nif, const struct udp_out *o, const void *data, uint32_t len);

/* Joins a multicast group on the interface, or holds it once more:
 * datagrams to it are taken in from then on, and the first holder
 * announces it by IGMP. KERR_INVAL for an address outside 224.0.0.0/4,
 * KERR_NOMEM when NET_GROUPS others are joined. */
int net_group_join(struct netif *nif, ip4_t group);

/* Gives one hold back; the last one leaves the group. KERR_NOENT when it
 * is not joined. */
int net_group_leave(struct netif *nif, ip4_t group);

bool net_group_joined(const struct netif *nif, ip4_t group);

/* The same from a chosen source address (0: let the stack choose), for a
 * socket bound to one. */
int net_udp_send_from(struct netif *nif, ip4_t src, ip4_t dst, uint16_t sport, uint16_t dport, const void *data,
                      uint32_t len);

/* Sends a UDP datagram whose Ethernet frame is addressed to the broadcast
 * MAC although its IP destination is one host. The netboot sweep uses this:
 * probing every address in a subnet would otherwise need an ARP resolution
 * each, and only one packet can wait for ARP at a time. Every host on the
 * segment sees the frame and every one but the addressee drops it, exactly
 * as it would drop a misdelivered unicast. */
int net_udp_send_unresolved(struct netif *nif, ip4_t dst, uint16_t sport, uint16_t dport, const void *data,
                            uint32_t len);

/* The largest UDP payload one frame carries over IPv6: a 40-byte header. */
#define NET_UDP6_MAX (ETH_MTU - 40u - 8u)

/* Sends a UDP datagram over IPv6 from our link-local address. Only the link
 * is reachable — fe80::/10 and the link-scope groups ff02::/16 — so anything
 * else is KERR_NETUNREACH, which is what a host with no IPv6 route says.
 * KERR_AGAIN: held while the neighbour is asked, sent when it answers. */
int net_udp6_send(struct netif *nif, const uint8_t dst[16], uint16_t sport, uint16_t dport, const void *data,
                  uint32_t len);

/* True when `ip` is on the link, which is all of IPv6 this host reaches:
 * fe80::/10 and the link-scope groups ff02::/16. */
bool net_ip6_on_link(const uint8_t ip[16]);

/* Where an upper protocol writes its header and data before net_ip6_send:
 * after the 40-byte IPv6 header, so not where net_l4_buffer points. */
uint8_t *net_l4_buffer6(struct netif *nif);

/* The largest upper-protocol payload one IPv6 frame carries. */
#define NET_L4_MAX6 (ETH_MTU - 40u)

/* Sends what is at net_l4_buffer6 to dst from our link-local address, the
 * upper header's checksum (at the protocol's own offset) filled here over
 * IPv6's pseudo-header. KERR_NETUNREACH off the link; KERR_AGAIN while the
 * neighbour is asked, the packet held. */
int net_ip6_send(struct netif *nif, const uint8_t dst[16], uint8_t proto, uint32_t len);

/* The pseudo-header sum an upper checksum over IPv6 starts from. */
uint32_t net_ip6_pseudo_sum(const uint8_t *src, const uint8_t *dst, uint32_t len, uint8_t next);

/* True when `ip` is an IPv6 address of this interface (its link-local). */
bool net_ip6_is_local(const struct netif *nif, const uint8_t ip[16]);

/* Sends an ICMP echo request with 32 bytes of payload. */
int net_ping(struct netif *nif, ip4_t dst, uint16_t id, uint16_t seq);

/* The RFC 862 echo service as a UDP handler. It will not answer a
 * broadcast (fraggle) or a datagram from another small service's port (7,
 * 13, 19, 37: the echo/chargen ping-pong), and shares the ICMP rate limit. */
struct udp_handler net_echo_service(void);

/* RFC 1071 Internet checksum of len bytes, folded and complemented, with
 * sum as the running value of earlier parts (0 to start). */
uint16_t net_checksum(const void *data, uint32_t len, uint32_t sum);

/* The unfolded one's-complement sum, for checksums over several parts. */
uint32_t net_sum(const void *data, uint32_t len, uint32_t sum);

/* Parses a dotted quad of exactly len characters. KERR_OK or KERR_INVAL;
 * nothing but four decimal octets separated by dots is accepted. */
int ip4_parse(const char *text, uint32_t len, ip4_t *out);

/* Parses `a.b.c.d/n` of exactly len characters: an address and how many of
 * its leading bits name the network (1 to 32). KERR_OK or KERR_INVAL. */
int ip4_parse_with_prefix(const char *text, uint32_t len, ip4_t *ip, uint32_t *prefix);

/* Parses a hardware address of exactly len characters: six pairs of hex
 * digits with colons between. KERR_INVAL for any other shape, for a group
 * address (the first octet's lowest bit) and for all zeroes: neither can be
 * a station's own. */
int mac_parse(const char *text, uint32_t len, uint8_t out[ETH_ALEN]);

/* Formats ip as dotted quad into buf (16 bytes). */
const char *ip4_format(ip4_t ip, char buf[16]);

#endif
