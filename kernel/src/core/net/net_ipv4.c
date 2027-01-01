/* net_ipv4 — IPv4 (RFC 791) in and out, and ICMP echo (RFC 792). */
#include "core/errno.h"
#include "core/net/net_internal.h"
#include "core/net/net_filter.h"
#include "core/net/net_share.h"

#define IP_VERSION_IHL5  0x45u
#define IP_FLAG_MF       0x2000u
#define IP_FRAG_OFFSET   0x1fffu
#define ICMP_ECHO_REPLY  0u
#define ICMP_ECHO_REQUEST 8u
#define ICMP_HLEN        8u
#define PING_PAYLOAD     32u

static uint16_t ip_id;

/* Broadcast for us: all-ones, or our subnet's broadcast. */
static bool is_broadcast(const struct netif *nif, ip4_t dst) {
    return dst == IP4_BROADCAST || (nif->mask != 0 && dst == (nif->ip | ~nif->mask));
}

static void deliver_upper(struct netif *nif, uint8_t proto, ip4_t src, ip4_t dst, const uint8_t *p,
                          uint32_t len);

/* A source no real peer has: ours (a reflection or LAND), broadcast,
 * multicast or class E, or loopback. 0.0.0.0 is allowed: a DHCP server
 * may answer before addresses exist. */
static bool martian_src(const struct netif *nif, ip4_t src) {
    return (nif->ip != 0 && src == nif->ip) || is_broadcast(nif, src) || (src >> 28) >= 0xeu || (src >> 24) == 127u;
}

/* A multicast packet is taken for a group somebody here joined, and only
 * as UDP or IGMP: an echo request to a group gets no reply (it would be a
 * smurf amplifier) and TCP has no business there. All-hosts is heard for
 * IGMP's queries alone. */
static bool accept_group(const struct netif *nif, ip4_t dst, uint8_t proto) {
    if (proto == IPPROTO_IGMP) {
        return dst == IP4_ALL_HOSTS || net_group_joined(nif, dst);
    }
    return proto == IPPROTO_UDP && net_group_joined(nif, dst);
}

/* Accept unicast to our address and joined groups; while unconfigured,
 * only broadcast (DHCP) and those. */
static bool accept_dst(const struct netif *nif, ip4_t dst, uint8_t proto) {
    if (ip4_is_multicast(dst)) {
        return accept_group(nif, dst, proto);
    }
    return (nif->ip != 0 && dst == nif->ip) || is_broadcast(nif, dst);
}

/* Whether a packet is for this host. Local ones (the loop queue's) skip the
 * martian-source check, their source being ours by design; a group's are
 * local when the sender asked to hear itself. */
static bool is_ours(const struct netif *nif, const uint8_t *p, bool local) {
    ip4_t src = get32(p + 12), dst = get32(p + 16);
    if (local) {
        return net_is_local(nif, dst) || accept_group(nif, dst, p[9]);
    }
    return accept_dst(nif, dst, p[9]) && !martian_src(nif, src);
}

/* Header checks: version, length fields within the packet, checksum. */
static int validate(const struct netif *nif, const uint8_t *p, uint32_t len, uint32_t *hlen, uint32_t *total) {
    (void)nif;
    if (len < IP_HLEN || (p[0] >> 4) != 4u) {
        return KERR_INVAL;
    }
    *hlen = (uint32_t)(p[0] & 0xfu) * 4u;
    *total = get16(p + 2);
    if (*hlen < IP_HLEN || *hlen > *total || *total > len) {
        return KERR_INVAL;
    }
    return net_checksum(p, *hlen, 0) == 0 ? KERR_OK : KERR_FAULT;
}

struct netif *net_link_owning(const struct netif *nif, ip4_t ip) {
    for (struct netif *l = nif->stack; l != NULL && ip != 0; l = l->link_next) {
        if (l->ip == ip) {
            return l;
        }
    }
    return NULL;
}

bool net_has_address(const struct netif *nif) {
    for (const struct netif *l = nif->stack; l != NULL; l = l->link_next) {
        if (l->ip != 0) {
            return true;
        }
    }
    return false;
}

bool net_is_local(const struct netif *nif, ip4_t ip) {
    return (ip >> 24) == 127u || net_link_owning(nif, ip) != NULL;
}

/* Queues a locally addressed packet; it is delivered after the current
 * input (or right away from a send outside input), never re-entrantly. */
static int loop_queue(struct netif *from, uint32_t ip_len) {
    struct netif *nif = from->stack; /* one queue for every interface's local packets */
    uint32_t slot;
    if (nif->loop_count == NET_LOOP_QUEUE) {
        nif->stats.drop_loop_full++;
        return KERR_AGAIN;
    }
    slot = (nif->loop_head + nif->loop_count++) % NET_LOOP_QUEUE;
    net_copy(nif->loop[slot], TX_IP(from), ip_len);
    nif->loop_len[slot] = ip_len;
    nif->stats.lo_packets++;
    nif->stats.lo_bytes += ip_len;
    if (nif->input_depth == 0) {
        ipv4_drain_loop(nif);
    }
    return KERR_OK;
}

static void deliver(struct netif *nif, const uint8_t *p, uint32_t len, bool local);

void ipv4_drain_loop(struct netif *nif) {
    nif->input_depth++;
    while (nif->loop_count > 0) {
        uint32_t slot = nif->loop_head;
        nif->loop_head = (nif->loop_head + 1u) % NET_LOOP_QUEUE;
        nif->loop_count--;
        deliver(nif, nif->loop[slot], nif->loop_len[slot], true);
    }
    nif->input_depth--;
}

void ipv4_input(struct netif *nif, const uint8_t *p, uint32_t len) {
    deliver(nif, p, len, false);
}

/* Hands a checked packet of ours to its protocol. */
static void hand_up(struct netif *nif, const uint8_t *p, uint32_t hlen, uint32_t total) {
    ip4_t src = get32(p + 12), dst = get32(p + 16);
    if (p[9] == IPPROTO_ICMP) {
        icmp_input(nif, src, dst, p[8], p + hlen, total - hlen);
    } else if (p[9] == IPPROTO_UDP) {
        udp_input(nif, src, dst, p + hlen, total - hlen);
    } else if (p[9] == IPPROTO_IGMP) {
        igmp_input(nif, dst, p + hlen, total - hlen);
    } else {
        deliver_upper(nif, p[9], src, dst, p + hlen, total - hlen);
    }
}

/* One IPv4 packet in. */
static void deliver(struct netif *nif, const uint8_t *p, uint32_t len, bool local) {
    uint32_t hlen, total;
    int rc = validate(nif, p, len, &hlen, &total);
    if (rc != KERR_OK) {
        rc == KERR_FAULT ? nif->stats.drop_checksum++ : nif->stats.drop_malformed++;
        return;
    }
    if (get16(p + 6) & (IP_FLAG_MF | IP_FRAG_OFFSET)) {
        nif->stats.drop_fragment++;
        return;
    }
    if (!local && net_share_takes(nif, p, hlen, total)) {
        return;
    }
    if (!is_ours(nif, p, local)) {
        nif->stats.drop_not_ours++;
        return;
    }
    if (!local && !net_filter_admits(nif, p, hlen, total)) {
        return;
    }
    hand_up(nif, p, hlen, total);
}

/* Hands a packet to whatever registered for its protocol number. */
static void deliver_upper(struct netif *nif, uint8_t proto, ip4_t src, ip4_t dst, const uint8_t *p,
                          uint32_t len) {
    for (uint32_t i = 0; i < NET_IP_PROTOS; i++) {
        if (nif->stack->ip_handler[i].input != NULL && nif->stack->ip_proto[i] == proto) {
            nif->stack->ip_handler[i].input(nif->stack->ip_handler[i].self, nif, src, dst, p, len);
            return;
        }
    }
    nif->stats.drop_not_ours++;
}

int net_ip_register(struct netif *link, uint8_t proto, const struct ip_handler *h) {
    struct netif *nif = link->stack;
    for (uint32_t i = 0; i < NET_IP_PROTOS; i++) {
        if (nif->ip_handler[i].input != NULL && nif->ip_proto[i] == proto) {
            return KERR_EXIST;
        }
    }
    for (uint32_t i = 0; i < NET_IP_PROTOS; i++) {
        if (nif->ip_handler[i].input == NULL) {
            nif->ip_proto[i] = proto;
            nif->ip_handler[i] = *h;
            return KERR_OK;
        }
    }
    return KERR_NOMEM;
}

int net_ip_send(struct netif *nif, ip4_t dst, uint8_t proto, uint32_t payload_len) {
    return ipv4_send(nif, dst, proto, payload_len);
}

int net_ip_send_from(struct netif *nif, ip4_t src, ip4_t dst, uint8_t proto, uint32_t payload_len) {
    return ipv4_send_from(nif, src, dst, proto, payload_len);
}

ip4_t net_source_for(const struct netif *nif, ip4_t dst) {
    return ipv4_source_for(nif, dst);
}

uint8_t *net_l4_buffer(struct netif *nif) {
    return TX_L4(nif);
}

/* How specific the interface's own subnet is, so that an explicit route can
 * be compared against it rather than assumed to beat it or lose to it. */
static uint32_t on_link_len(const struct netif *nif) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < 32u; i++) {
        n += (nif->mask >> i) & 1u;
    }
    return n;
}

/* The next hop for dst: the most specific route that covers it.
 *
 * Three sources, ranked by prefix length rather than by precedence, which is
 * what keeps a specific route from being beaten by a general one that
 * happens to be consulted first:
 *
 *   - the **routing table**, for anything the operator or a protocol added;
 *   - the interface's **own subnet**, which is a route (direct, `nif->mask`)
 *     that is not in the table;
 *   - the **default gateway**, which is a route of length zero.
 *
 * With an empty table this is exactly the two rules it replaced, which is
 * the property that matters: every existing caller is unchanged. */
static ip4_t next_hop(const struct netif *nif, ip4_t dst) {
    uint32_t from_table = NET_ROUTE_NONE;
    ip4_t via = net_route_lookup(nif, dst, &from_table);
    bool on_link = nif->mask != 0 && (dst & nif->mask) == (nif->ip & nif->mask);
    if (is_broadcast(nif, dst)) {
        return dst;
    }
    if (from_table != NET_ROUTE_NONE && !(on_link && on_link_len(nif) > from_table)) {
        /* A gateway of zero means the table called this prefix on-link. */
        return via != 0 ? via : dst;
    }
    if (on_link) {
        return dst;
    }
    return nif->gateway != 0 ? nif->gateway : dst;
}

/* How well `nif` reaches dst: -1 not at all, 0 by its gateway, more for a
 * route that names dst's network (its own subnet or its table's), by how
 * specific that route is. */
static int reach(const struct netif *nif, ip4_t dst) {
    uint32_t from_table = NET_ROUTE_NONE;
    int best = nif->gateway != 0 ? 0 : -1;
    if (nif->ip == 0 || nif->no_carrier) {
        return -1;
    }
    (void)net_route_lookup(nif, dst, &from_table);
    if (from_table != NET_ROUTE_NONE && (int)from_table + 1 > best) {
        best = (int)from_table + 1;
    }
    if (nif->mask != 0 && (dst & nif->mask) == (nif->ip & nif->mask) && (int)on_link_len(nif) + 1 > best) {
        best = (int)on_link_len(nif) + 1;
    }
    return best;
}

struct netif *net_way_out(struct netif *nif, ip4_t src, ip4_t dst) {
    struct netif *best = nif, *owner = net_link_owning(nif, src);
    int best_reach = reach(nif, dst);
    if (dst == IP4_BROADCAST || ip4_is_multicast(dst) || (dst >> 24) == 127u) {
        return nif;
    }
    if (owner != NULL) {
        return owner;
    }
    for (struct netif *l = nif->stack; l != NULL; l = l->link_next) {
        int r = reach(l, dst);
        if (r > best_reach || (r == best_reach && r >= 0 && l->metric < best->metric)) {
            best = l;
            best_reach = r;
        }
    }
    return best;
}

ip4_t ipv4_source_for(const struct netif *nif, ip4_t dst) {
    return (dst >> 24) == 127u ? IP4(127, 0, 0, 1) : net_way_out((struct netif *)(uintptr_t)nif, 0, dst)->ip;
}

static void write_header(struct netif *nif, const struct ip_out *o, uint32_t payload_len) {
    uint8_t *h = TX_IP(nif);
    h[0] = IP_VERSION_IHL5;
    h[1] = 0;
    put16(h + 2, (uint16_t)(IP_HLEN + payload_len));
    put16(h + 4, ip_id++);
    put16(h + 6, 0);
    h[8] = o->ttl;
    h[9] = o->proto;
    put16(h + 10, 0);
    put32(h + 12, o->src != 0 ? o->src : ((o->dst >> 24) == 127u ? IP4(127, 0, 0, 1) : nif->ip));
    put32(h + 16, o->dst);
    put16(h + 10, net_checksum(h, IP_HLEN, 0));
}

/* Keeps the packet in nif->tx until hop's MAC is known: in a free place, or in the oldest one's when none is. */
static int hold(struct netif *nif, ip4_t hop, uint32_t ip_len) {
    uint32_t at = nif->held_next % NET_HELD;
    for (uint32_t i = 0; i < NET_HELD; i++) {
        if (nif->held_len[i] == 0) {
            at = i;
            break;
        }
    }
    nif->held_next = at + 1u;
    net_copy(nif->held[at], TX_IP(nif), ip_len);
    nif->held_len[at] = ip_len;
    nif->held_hop[at] = hop;
    (void)arp_request(nif, hop);
    return KERR_AGAIN;
}

/* A packet to a group: to the group's own MAC, with no ARP. A TTL of 0
 * keeps it off the wire, and a sender that asked to hear itself is given
 * its copy after the frame has gone. */
static int emit_to_group(struct netif *nif, const struct ip_out *o, uint32_t ip_len) {
    uint8_t mac[ETH_ALEN];
    int rc = KERR_OK;
    net_group_mac(o->dst, mac);
    if (o->ttl != 0) {
        rc = eth_send(nif, mac, ETHERTYPE_IPV4, ip_len);
    }
    if (o->loop && net_group_joined(nif, o->dst)) {
        (void)loop_queue(nif, ip_len);
    }
    return rc;
}

/* The interface the packet in `asked`'s buffer leaves by, the payload moved
 * into that interface's own buffer when it is another one. A packet forced
 * to the broadcast hardware address (DHCP before an address) stays. */
static struct netif *on_its_way_out(struct netif *asked, const struct ip_out *o, uint32_t payload_len) {
    struct netif *out = o->unresolved ? asked : net_way_out(asked, o->src, o->dst);
    if (out != asked) {
        net_copy(TX_L4(out), TX_L4(asked), payload_len);
    }
    return out;
}

/* Sends what is in nif->tx. */
static int ipv4_emit(struct netif *nif, const struct ip_out *o, uint32_t payload_len) {
    ip4_t hop;
    const struct arp_entry *e;
    if (payload_len > ETH_MTU - IP_HLEN) {
        return KERR_INVAL;
    }
    nif = on_its_way_out(nif, o, payload_len);
    if (o->proto == IPPROTO_UDP && payload_len >= UDP_HLEN) {
        net_filter_sent_udp(nif, o->dst, get16(TX_L4(nif)), get16(TX_L4(nif) + 2));
    }
    hop = next_hop(nif, o->dst);
    write_header(nif, o, payload_len);
    if (net_is_local(nif, o->dst)) {
        return loop_queue(nif, IP_HLEN + payload_len);
    }
    if (ip4_is_multicast(o->dst)) {
        return emit_to_group(nif, o, IP_HLEN + payload_len);
    }
    if (o->unresolved || is_broadcast(nif, o->dst)) {
        return eth_send(nif, mac_broadcast, ETHERTYPE_IPV4, IP_HLEN + payload_len);
    }
    e = arp_lookup(nif, hop);
    if (e == NULL) {
        return hold(nif, hop, IP_HLEN + payload_len);
    }
    return eth_send(nif, e->mac, ETHERTYPE_IPV4, IP_HLEN + payload_len);
}

int ipv4_pass(struct netif *out, uint32_t ip_len) {
    ip4_t hop = next_hop(out, get32(TX_IP(out) + 16));
    const struct arp_entry *e = arp_lookup(out, hop);
    if (e == NULL) {
        return hold(out, hop, ip_len);
    }
    return eth_send(out, e->mac, ETHERTYPE_IPV4, ip_len);
}

int ipv4_send_as(struct netif *nif, const struct ip_out *o, uint32_t payload_len) {
    return ipv4_emit(nif, o, payload_len);
}

/* The TTL a packet gets when its sender names none. */
static uint8_t usual_ttl(ip4_t dst) {
    return ip4_is_multicast(dst) ? IP_GROUP_TTL : IP_DEFAULT_TTL;
}

int ipv4_send(struct netif *nif, ip4_t dst, uint8_t proto, uint32_t payload_len) {
    return ipv4_send_from(nif, 0, dst, proto, payload_len);
}

int ipv4_send_from(struct netif *nif, ip4_t src, ip4_t dst, uint8_t proto, uint32_t payload_len) {
    struct ip_out o = {.src = src, .dst = dst, .proto = proto, .ttl = usual_ttl(dst)};
    return ipv4_emit(nif, &o, payload_len);
}

int ipv4_send_unresolved(struct netif *nif, ip4_t dst, uint8_t proto, uint32_t payload_len) {
    struct ip_out o = {.dst = dst, .proto = proto, .ttl = usual_ttl(dst), .unresolved = true};
    return ipv4_emit(nif, &o, payload_len);
}

void ipv4_release_held(struct netif *nif, ip4_t hop) {
    const struct arp_entry *e = arp_lookup(nif, hop);
    for (uint32_t i = 0; e != NULL && i < NET_HELD; i++) {
        if (nif->held_len[i] == 0 || nif->held_hop[i] != hop) {
            continue;
        }
        net_copy(TX_IP(nif), nif->held[i], nif->held_len[i]);
        (void)eth_send(nif, e->mac, ETHERTYPE_IPV4, nif->held_len[i]);
        nif->held_len[i] = 0;
    }
}

/* Echo request: the same identifier, sequence and data come back. */
static void echo_reply(struct netif *nif, ip4_t src, ip4_t asked, const uint8_t *p, uint32_t len) {
    uint8_t *r = TX_L4(nif);
    if (nif->icmp_tokens == 0) {
        nif->stats.drop_rate_limited++;
        return;
    }
    nif->icmp_tokens--;
    net_copy(r, p, len);
    r[0] = ICMP_ECHO_REPLY;
    put16(r + 2, 0);
    put16(r + 2, net_checksum(r, len, 0));
    (void)ipv4_send_from(nif, asked, src, IPPROTO_ICMP, len); /* from the address that was asked */
}

/* Echo requests to a broadcast address are ignored (no smurf amplifier). */
void icmp_input(struct netif *nif, ip4_t src, ip4_t dst, uint8_t ttl, const uint8_t *p, uint32_t len) {
    struct icmp_origin from = {.ip = src, .ttl = ttl};
    if (len < ICMP_HLEN || len > ETH_MTU - IP_HLEN) {
        nif->stats.drop_malformed++;
        return;
    }
    if (net_checksum(p, len, 0) != 0) {
        nif->stats.drop_checksum++;
        return;
    }
    if (p[0] == ICMP_ECHO_REQUEST && src != 0 && !is_broadcast(nif, dst) && !ip4_is_multicast(dst)) {
        echo_reply(nif, src, dst, p, len);
    } else if (p[0] == ICMP_ECHO_REPLY && icmp_deliver_reply(nif, &from, p, len)) {
        return;
    } else if (p[0] == ICMP_ECHO_REPLY && nif->events.echo_reply != NULL) {
        nif->events.echo_reply(nif->events.self, src, get16(p + 6));
    }
}

int net_ping(struct netif *nif, ip4_t dst, uint16_t id, uint16_t seq) {
    uint8_t *r = TX_L4(nif);
    r[0] = ICMP_ECHO_REQUEST;
    r[1] = 0;
    put16(r + 2, 0);
    put16(r + 4, id);
    put16(r + 6, seq);
    for (uint32_t i = 0; i < PING_PAYLOAD; i++) {
        r[ICMP_HLEN + i] = (uint8_t)('a' + i % 26u);
    }
    put16(r + 2, net_checksum(r, ICMP_HLEN + PING_PAYLOAD, 0));
    return ipv4_send(nif, dst, IPPROTO_ICMP, ICMP_HLEN + PING_PAYLOAD);
}

bool ipv4_is_broadcast(const struct netif *nif, ip4_t dst) {
    return is_broadcast(nif, dst);
}
