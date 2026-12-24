/* net_group — the IPv4 multicast groups this host has joined, and IGMPv2
 * (RFC 2236), which tells the link's routers and snooping switches about
 * them.
 *
 * A group is held once for each socket that joined it; the first holder
 * announces it and the last one's leaving says so. Reports asked for by a
 * query are sent from the tick, at most one a group for each query window,
 * so a flood of queries cannot be turned into a flood of reports. */
#include "core/errno.h"
#include "core/net/net_internal.h"

#define IGMP_QUERY       0x11u
#define IGMP_REPORT      0x16u
#define IGMP_LEAVE       0x17u
#define IGMP_LEN         8u
#define IGMP_IP_HLEN     24u          /* 20, and the Router Alert option */
#define IGMP_IP_IHL6     0x46u
#define IGMP_TOS         0xc0u        /* internetwork control */
#define IP_ROUTER_ALERT  0x94040000u  /* RFC 2113 */
#define IP4_ALL_ROUTERS  IP4(224, 0, 0, 2)
#define REPORT_AGAIN_MS  500u         /* the join's second, unasked report */
#define REPORT_SPREAD_MS 100u         /* between the reports one query asks for */
#define HOLDERS_MAX      0xffffu

/* The slot holding group, or -1. A free slot holds group 0. */
static int slot_of(const struct netif *nif, ip4_t group) {
    for (uint32_t i = 0; i < NET_GROUPS; i++) {
        if (nif->group[i].ip == group) {
            return (int)i;
        }
    }
    return -1;
}

void net_group_mac(ip4_t group, uint8_t mac[ETH_ALEN]) {
    mac[0] = 0x01;
    mac[1] = 0x00;
    mac[2] = 0x5e;
    mac[3] = (uint8_t)((group >> 16) & 0x7fu);
    mac[4] = (uint8_t)(group >> 8);
    mac[5] = (uint8_t)group;
}

bool net_group_joined(const struct netif *nif, ip4_t group) {
    return ip4_is_multicast(group) && slot_of(nif, group) >= 0;
}

/* Frames to the MAC of a joined group, or of all-hosts (IGMP's queries).
 * Thirty-two groups share each MAC, so the IP layer asks again by address. */
bool net_group_wants_frame(const struct netif *nif, const uint8_t *dst_mac) {
    uint8_t mac[ETH_ALEN];
    net_group_mac(IP4_ALL_HOSTS, mac);
    if (mac_equal(dst_mac, mac)) {
        return true;
    }
    for (uint32_t i = 0; i < NET_GROUPS; i++) {
        if (nif->group[i].ip != 0) {
            net_group_mac(nif->group[i].ip, mac);
            if (mac_equal(dst_mac, mac)) {
                return true;
            }
        }
    }
    return false;
}

/* IGMP's own IPv4 header: TTL 1 and the Router Alert option, which the
 * stack's ordinary header has no room for. */
static void igmp_ip_header(struct netif *nif, ip4_t dst) {
    uint8_t *h = TX_IP(nif);
    h[0] = IGMP_IP_IHL6;
    h[1] = IGMP_TOS;
    put16(h + 2, (uint16_t)(IGMP_IP_HLEN + IGMP_LEN));
    put16(h + 4, 0);
    put16(h + 6, 0);
    h[8] = 1;
    h[9] = IPPROTO_IGMP;
    put16(h + 10, 0);
    put32(h + 12, nif->ip);
    put32(h + 16, dst);
    put32(h + 20, IP_ROUTER_ALERT);
    put16(h + 10, net_checksum(h, IGMP_IP_HLEN, 0));
}

static void igmp_send(struct netif *nif, uint8_t type, ip4_t dst, ip4_t group) {
    uint8_t *m = TX_IP(nif) + IGMP_IP_HLEN;
    uint8_t mac[ETH_ALEN];
    igmp_ip_header(nif, dst);
    m[0] = type;
    m[1] = 0;
    put16(m + 2, 0);
    put32(m + 4, group);
    put16(m + 2, net_checksum(m, IGMP_LEN, 0));
    net_group_mac(dst, mac);
    (void)eth_send(nif, mac, ETHERTYPE_IPV4, IGMP_IP_HLEN + IGMP_LEN);
}

/* All-hosts is every host's group and is never reported (RFC 2236 §9). */
static bool is_reported(ip4_t group) {
    return group != 0 && group != IP4_ALL_HOSTS;
}

int net_group_join(struct netif *nif, ip4_t group) {
    int slot = slot_of(nif, group);
    struct net_group *g;
    if (!ip4_is_multicast(group)) {
        return KERR_INVAL;
    }
    slot = slot >= 0 ? slot : slot_of(nif, 0);
    if (slot < 0 || nif->group[slot].holders == HOLDERS_MAX) {
        return KERR_NOMEM;
    }
    g = &nif->group[slot];
    g->ip = group;
    if (g->holders++ == 0 && is_reported(group)) {
        igmp_send(nif, IGMP_REPORT, group, group);
        g->report_at_ms = nif->now_ms + REPORT_AGAIN_MS;
    }
    return KERR_OK;
}

int net_group_leave(struct netif *nif, ip4_t group) {
    int slot = ip4_is_multicast(group) ? slot_of(nif, group) : -1;
    if (slot < 0) {
        return KERR_NOENT;
    }
    if (--nif->group[slot].holders == 0) {
        nif->group[slot] = (struct net_group){0};
        if (is_reported(group)) {
            igmp_send(nif, IGMP_LEAVE, IP4_ALL_ROUTERS, group);
        }
    }
    return KERR_OK;
}

/* A query asks all groups (group 0, sent to all-hosts) or one (sent to it).
 * A group with a report already due keeps its time. */
static void note_query(struct netif *nif, ip4_t dst, ip4_t asked) {
    if (asked == 0 ? dst != IP4_ALL_HOSTS : dst != asked) {
        nif->stats.drop_not_ours++;
        return;
    }
    for (uint32_t i = 0; i < NET_GROUPS; i++) {
        struct net_group *g = &nif->group[i];
        if (is_reported(g->ip) && (asked == 0 || asked == g->ip) && g->report_at_ms == 0) {
            g->report_at_ms = nif->now_ms + REPORT_SPREAD_MS * (i + 1u);
        }
    }
}

void igmp_input(struct netif *nif, ip4_t dst, const uint8_t *p, uint32_t len) {
    if (len < IGMP_LEN) {
        nif->stats.drop_malformed++;
        return;
    }
    if (net_checksum(p, len, 0) != 0) {
        nif->stats.drop_checksum++;
        return;
    }
    if (p[0] == IGMP_QUERY) {
        note_query(nif, dst, get32(p + 4));
    }
}

void igmp_tick(struct netif *nif) {
    for (uint32_t i = 0; i < NET_GROUPS; i++) {
        struct net_group *g = &nif->group[i];
        if (g->report_at_ms != 0 && nif->now_ms >= g->report_at_ms) {
            g->report_at_ms = 0;
            igmp_send(nif, IGMP_REPORT, g->ip, g->ip);
        }
    }
}

uint64_t igmp_next_deadline_ms(const struct netif *nif) {
    uint64_t next = 0;
    for (uint32_t i = 0; i < NET_GROUPS; i++) {
        next = net_sooner(next, nif->group[i].report_at_ms);
    }
    return next;
}
