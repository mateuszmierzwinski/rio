/* net_filter — see net_filter.h. */
#include "core/net/net_filter.h"

#include "core/errno.h"
#include "core/net/net_internal.h"

#define PROTO_TCP      6u
#define TCP_FLAGS      13u
#define TCP_SYN        0x02u
#define TCP_ACK        0x10u
#define ICMP_ECHO      8u
#define PROTO_ICMP6    58u
#define ICMP6_ECHO     128u
#define ANSWER_WAIT_MS 120000u

void net_filter_attach(struct netif *stack, struct net_filter *filter) {
    stack->filter = filter;
}

int net_filter_allow(struct net_filter *f, uint8_t proto, uint16_t lo, uint16_t hi) {
    if ((proto != PROTO_TCP && proto != IPPROTO_UDP) || lo == 0 || hi < lo) {
        return KERR_INVAL;
    }
    if (f->rules >= FILTER_RULES) {
        return KERR_NOSPC;
    }
    f->rule[f->rules++] = (struct filter_rule){.proto = proto, .lo = lo, .hi = hi};
    return KERR_OK;
}

void net_filter_clear(struct net_filter *f) {
    f->rules = 0;
}

static bool a_rule_opens(const struct net_filter *f, uint8_t proto, uint16_t port) {
    for (uint32_t i = 0; i < f->rules; i++) {
        if (f->rule[i].proto == proto && port >= f->rule[i].lo && port <= f->rule[i].hi) {
            return true;
        }
    }
    return false;
}

void net_filter_sent_udp(struct netif *nif, ip4_t remote, uint16_t local_port, uint16_t remote_port) {
    struct net_filter *f = nif->stack->filter;
    if (f == NULL || !f->on) {
        return;
    }
    f->answer[f->next_answer++ % FILTER_ANSWERS] = (struct filter_answer){
        .remote = remote, .remote_port = remote_port, .local_port = local_port, .sent_ms = nif->stack->now_ms + 1u};
}

/* An answer to a datagram sent a short while ago, from where it went. One
 * sent to everybody (a resolver's group, a broadcast) is answered by
 * whoever heard it, so only the ports are held to then. */
static bool is_an_answer(const struct net_filter *f, uint64_t now_ms, ip4_t src, uint16_t sport, uint16_t dport) {
    for (uint32_t i = 0; i < FILTER_ANSWERS; i++) {
        const struct filter_answer *a = &f->answer[i];
        bool to_many = a->remote == IP4_BROADCAST || ip4_is_multicast(a->remote);
        if (a->sent_ms != 0 && now_ms + 1u - a->sent_ms < ANSWER_WAIT_MS && a->local_port == dport &&
            (to_many || (a->remote == src && a->remote_port == sport))) {
            return true;
        }
    }
    return false;
}

/* A segment that opens a connection to this host needs an open port; any
 * other belongs to a connection that exists or is answered by TCP itself. */
static bool admits_tcp(const struct net_filter *f, const uint8_t *l4, uint32_t len) {
    if (len < 20u) {
        return false;
    }
    if ((l4[TCP_FLAGS] & (TCP_SYN | TCP_ACK)) != TCP_SYN) {
        return true;
    }
    return a_rule_opens(f, PROTO_TCP, get16(l4 + 2));
}

/* The address client's port is always heard: without it there is no
 * network to guard. */
static bool admits_udp(const struct net_filter *f, uint64_t now_ms, ip4_t src, const uint8_t *l4, uint32_t len) {
    uint16_t sport, dport;
    if (len < UDP_HLEN) {
        return false;
    }
    sport = get16(l4), dport = get16(l4 + 2);
    return dport == DHCP_CLIENT_PORT || a_rule_opens(f, IPPROTO_UDP, dport) ||
           is_an_answer(f, now_ms, src, sport, dport);
}

static bool admits(const struct net_filter *f, uint64_t now_ms, const uint8_t *p, uint32_t hlen, uint32_t total) {
    const uint8_t *l4 = p + hlen;
    uint32_t len = total - hlen;
    if (p[9] == PROTO_TCP) {
        return admits_tcp(f, l4, len);
    }
    if (p[9] == IPPROTO_UDP) {
        return admits_udp(f, now_ms, get32(p + 12), l4, len);
    }
    if (p[9] == IPPROTO_ICMP) {
        return len < 1u || l4[0] != ICMP_ECHO || f->ping;
    }
    return p[9] == IPPROTO_IGMP;
}

bool net_filter_admits(struct netif *nif, const uint8_t *p, uint32_t hlen, uint32_t total) {
    struct net_filter *f = nif->stack->filter;
    if (f == NULL || !f->on || nif->shares || admits(f, nif->stack->now_ms, p, hlen, total)) {
        return true;
    }
    f->refused++;
    return false;
}

static bool admits6(const struct net_filter *f, uint8_t next, const uint8_t *l4, uint32_t len) {
    if (next == PROTO_TCP) {
        return admits_tcp(f, l4, len);
    }
    if (next == IPPROTO_UDP) {
        return len >= UDP_HLEN && a_rule_opens(f, IPPROTO_UDP, get16(l4 + 2));
    }
    return next == PROTO_ICMP6 && (len < 1u || l4[0] != ICMP6_ECHO || f->ping);
}

bool net_filter_admits6(struct netif *nif, uint8_t next, const uint8_t *l4, uint32_t len) {
    struct net_filter *f = nif->stack->filter;
    if (f == NULL || !f->on || nif->shares || admits6(f, next, l4, len)) {
        return true;
    }
    f->refused++;
    return false;
}
