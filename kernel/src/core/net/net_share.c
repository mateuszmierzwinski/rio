/* net_share — see net_share.h. */
#include "core/net/net_share.h"

#include "core/errno.h"
#include "core/net/net_internal.h"

#define PROTO_TCP        6u
#define ICMP_ECHO        8u
#define ICMP_ECHO_REPLY  0u
#define IDLE_TCP_MS      1800000u
#define IDLE_UDP_MS      120000u
#define IDLE_ICMP_MS     30000u

/* Where, in a packet's transport header, the things translation touches
 * are: the port (or echo identifier) that names the inside computer, the
 * far end's port, and the checksum. */
struct shape {
    uint32_t own_port, far_port, sum;
    bool has_far_port, sum_covers_addresses;
};

void net_share_attach(struct netif *stack, struct net_share *share) {
    stack->share = share;
}

static uint64_t idle_limit(uint8_t proto) {
    return proto == PROTO_TCP ? IDLE_TCP_MS : proto == IPPROTO_UDP ? IDLE_UDP_MS : IDLE_ICMP_MS;
}

static bool is_live(const struct share_flow *f, uint64_t now_ms) {
    return f->proto != 0 && now_ms - f->seen_ms < idle_limit(f->proto);
}

uint32_t net_share_flows(const struct net_share *share, uint64_t now_ms) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < SHARE_FLOWS; i++) {
        n += is_live(&share->flow[i], now_ms) ? 1u : 0u;
    }
    return n;
}

/* The shape of a packet that can be passed, by its direction: an echo
 * request goes out and an echo reply comes back, nothing else of ICMP. */
static bool shape_of(uint8_t proto, const uint8_t *l4, uint32_t len, bool outbound, struct shape *s) {
    if (proto == PROTO_TCP && len >= 20u) {
        *s = (struct shape){.own_port = outbound ? 0u : 2u, .far_port = outbound ? 2u : 0u, .sum = 16u,
                            .has_far_port = true, .sum_covers_addresses = true};
        return true;
    }
    if (proto == IPPROTO_UDP && len >= UDP_HLEN) {
        *s = (struct shape){.own_port = outbound ? 0u : 2u, .far_port = outbound ? 2u : 0u, .sum = 6u,
                            .has_far_port = true, .sum_covers_addresses = true};
        return true;
    }
    if (proto == IPPROTO_ICMP && len >= 8u && l4[0] == (outbound ? ICMP_ECHO : ICMP_ECHO_REPLY)) {
        *s = (struct shape){.own_port = 4u, .sum = 2u};
        return true;
    }
    return false;
}

/* RFC 1624: a checksum after one 16-bit word of what it covers changed. */
static uint16_t sum_after(uint16_t sum, uint16_t old, uint16_t now) {
    uint32_t s = (uint32_t)(uint16_t)~sum + (uint16_t)~old + now;
    s = (s & 0xffffu) + (s >> 16);
    s = (s & 0xffffu) + (s >> 16);
    return (uint16_t)~s;
}

/* The transport checksum kept right for a new address and port. A UDP
 * datagram sent without one stays without. */
static void fix_the_sum(uint8_t *l4, const struct shape *s, uint8_t proto, ip4_t old_ip, ip4_t new_ip,
                        uint16_t new_port) {
    uint16_t sum = get16(l4 + s->sum);
    if (proto == IPPROTO_UDP && sum == 0) {
        return;
    }
    sum = sum_after(sum, get16(l4 + s->own_port), new_port);
    if (s->sum_covers_addresses) {
        sum = sum_after(sum, (uint16_t)(old_ip >> 16), (uint16_t)(new_ip >> 16));
        sum = sum_after(sum, (uint16_t)old_ip, (uint16_t)new_ip);
    }
    put16(l4 + s->sum, proto == IPPROTO_UDP && sum == 0 ? 0xffffu : sum);
}

/* The packet in `out`'s buffer given a new address at `at` (12: source,
 * 16: destination) and a new port, one hop older, its sums right again. */
static void translate(struct netif *out, uint32_t hlen, const struct shape *s, uint32_t at, ip4_t ip,
                      uint16_t port) {
    uint8_t *h = TX_IP(out), *l4 = h + hlen;
    fix_the_sum(l4, s, h[9], get32(h + at), ip, port);
    put16(l4 + s->own_port, port);
    put32(h + at, ip);
    h[8]--;
    put16(h + 10, 0);
    put16(h + 10, net_checksum(h, hlen, 0));
}

static struct share_flow *flow_of_inside(struct net_share *sh, const struct share_flow *want, uint64_t now_ms) {
    for (uint32_t i = 0; i < SHARE_FLOWS; i++) {
        struct share_flow *f = &sh->flow[i];
        if (is_live(f, now_ms) && f->proto == want->proto && f->inside_ip == want->inside_ip &&
            f->inside_port == want->inside_port && f->remote_ip == want->remote_ip &&
            f->remote_port == want->remote_port) {
            return f;
        }
    }
    return NULL;
}

static struct share_flow *flow_of_outside(struct net_share *sh, const struct share_flow *want, uint64_t now_ms) {
    for (uint32_t i = 0; i < SHARE_FLOWS; i++) {
        struct share_flow *f = &sh->flow[i];
        if (is_live(f, now_ms) && f->proto == want->proto && f->outside_port == want->outside_port &&
            f->remote_ip == want->remote_ip && f->remote_port == want->remote_port) {
            return f;
        }
    }
    return NULL;
}

static bool port_is_worn(const struct net_share *sh, uint8_t proto, uint16_t port, uint64_t now_ms) {
    for (uint32_t i = 0; i < SHARE_FLOWS; i++) {
        if (is_live(&sh->flow[i], now_ms) && sh->flow[i].proto == proto && sh->flow[i].outside_port == port) {
            return true;
        }
    }
    return false;
}

/* A place for a new conversation with an outside port nobody of its
 * protocol wears, or NULL when every place is taken by a live one. */
static struct share_flow *new_flow(struct net_share *sh, const struct share_flow *want, uint64_t now_ms) {
    struct share_flow *f = NULL;
    uint16_t port;
    for (uint32_t i = 0; i < SHARE_FLOWS && f == NULL; i++) {
        f = is_live(&sh->flow[i], now_ms) ? NULL : &sh->flow[i];
    }
    if (f == NULL) {
        return NULL;
    }
    do {
        port = (uint16_t)(SHARE_PORT_LO + sh->next_port++ % SHARE_PORT_COUNT);
    } while (port_is_worn(sh, want->proto, port, now_ms));
    *f = *want;
    f->outside_port = port;
    f->seen_ms = now_ms;
    return f;
}

/* Sends the packet in `out`'s buffer on, counted. */
static void pass(struct netif *out, uint32_t total, uint64_t *counter) {
    int rc = ipv4_pass(out, total);
    if (rc == KERR_OK || rc == KERR_AGAIN) {
        (*counter)++;
    }
}

/* From an inside computer to the world: under the uplink's address. */
static void pass_out(struct net_share *sh, struct netif *nif, const uint8_t *p, uint32_t hlen, uint32_t total) {
    struct netif *up = sh->uplink;
    struct shape s;
    struct share_flow want = {.proto = p[9], .inside_ip = get32(p + 12), .remote_ip = get32(p + 16), .inside = nif};
    struct share_flow *f;
    if (p[8] <= 1u || up->ip == 0 || up->no_carrier || !shape_of(p[9], p + hlen, total - hlen, true, &s)) {
        sh->refused++;
        return;
    }
    want.inside_port = get16(p + hlen + s.own_port);
    want.remote_port = s.has_far_port ? get16(p + hlen + s.far_port) : 0u;
    f = flow_of_inside(sh, &want, up->now_ms);
    if (f == NULL && (f = new_flow(sh, &want, up->now_ms)) == NULL) {
        sh->refused++;
        return;
    }
    f->seen_ms = up->now_ms;
    net_copy(TX_IP(up), p, total);
    translate(up, hlen, &s, 12u, up->ip, f->outside_port);
    pass(up, total, &sh->passed_out);
}

/* An answer from the world to a conversation held: back to its computer.
 * False when no conversation is its (then it is this host's own). */
static bool pass_in(struct net_share *sh, struct netif *up, const uint8_t *p, uint32_t hlen, uint32_t total) {
    struct shape s;
    struct share_flow want = {.proto = p[9], .remote_ip = get32(p + 12)};
    struct share_flow *f;
    if (!shape_of(p[9], p + hlen, total - hlen, false, &s)) {
        return false;
    }
    want.outside_port = get16(p + hlen + s.own_port);
    want.remote_port = s.has_far_port ? get16(p + hlen + s.far_port) : 0u;
    f = flow_of_outside(sh, &want, up->now_ms);
    if (f == NULL) {
        return false;
    }
    if (p[8] > 1u && f->inside->shares && !f->inside->no_carrier) {
        f->seen_ms = up->now_ms;
        net_copy(TX_IP(f->inside), p, total);
        translate(f->inside, hlen, &s, 16u, f->inside_ip, f->inside_port);
        pass(f->inside, total, &sh->passed_in);
    }
    return true;
}

/* Whether a packet from inside is for this host itself (its address there,
 * a broadcast, a group) and not for the world. */
static bool is_for_this_host(const struct netif *nif, ip4_t dst) {
    return net_is_local(nif, dst) || ipv4_is_broadcast(nif, dst) || ip4_is_multicast(dst);
}

bool net_share_admitted(const struct net_share *share, ip4_t computer) {
    for (uint32_t i = 0; i < SHARE_ADMITTED; i++) {
        if (computer != 0 && share->admitted[i] == computer) {
            return true;
        }
    }
    return false;
}

bool net_share_admit(struct net_share *share, ip4_t computer) {
    if (computer == 0 || net_share_admitted(share, computer)) {
        return computer != 0;
    }
    for (uint32_t i = 0; i < SHARE_ADMITTED; i++) {
        if (share->admitted[i] == 0) {
            share->admitted[i] = computer;
            return true;
        }
    }
    return false;
}

void net_share_forget(struct net_share *share, ip4_t computer) {
    for (uint32_t i = 0; i < SHARE_ADMITTED; i++) {
        if (share->admitted[i] == computer) {
            share->admitted[i] = 0;
        }
    }
}

void net_share_forget_all(struct net_share *share) {
    for (uint32_t i = 0; i < SHARE_ADMITTED; i++) {
        share->admitted[i] = 0;
    }
}

bool net_share_takes(struct netif *nif, const uint8_t *p, uint32_t hlen, uint32_t total) {
    struct net_share *sh = nif->stack->share;
    ip4_t dst = get32(p + 16);
    if (sh == NULL || !sh->on || sh->uplink == NULL || total > ETH_MTU) {
        return false;
    }
    if (nif->shares) {
        if (is_for_this_host(nif, dst)) {
            return false;
        }
        if (nif->gated && !net_share_admitted(sh, get32(p + 12))) {
            sh->held++;
            return true; /* not yet let in: nothing of it goes anywhere */
        }
        pass_out(sh, nif, p, hlen, total);
        return true;
    }
    return nif == sh->uplink && nif->ip != 0 && dst == nif->ip && pass_in(sh, nif, p, hlen, total);
}
