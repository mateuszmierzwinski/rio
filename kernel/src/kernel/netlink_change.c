/* netlink_change — see netlink_change.h.
 *
 * Every length in a request is the sender's claim. The fixed part is read
 * only when nlmsg_len covers it, and each attribute only when its own length
 * fits inside the message; anything else is EINVAL, never a guess. */
#include "kernel/netlink_change.h"

#include "core/errno.h"

#define NL_ESRCH KERR_SRCH /* what Linux answers for a route it does not have */
#define NL_EADDRNOTAVAIL (-99)
#define NLA_TYPE_MASK 0x3fffu /* the nested and byte-order flags are not part of the type */
#define RT_TABLE_UNSPEC 0u

/* Copies the fixed part after the header into out (n bytes), if the
 * message holds it. */
static bool fixed_part(const struct nlmsghdr *req, void *out, uint32_t n) {
    const uint8_t *src = (const uint8_t *)req + NLMSG_HDRLEN;
    if (req->nlmsg_len < NLMSG_HDRLEN + n) {
        return false;
    }
    for (uint32_t i = 0; i < n; i++) {
        ((uint8_t *)out)[i] = src[i];
    }
    return true;
}

/* The value of attribute `type`, if the message carries it with exactly
 * `want` bytes; NULL when absent, malformed or of another size. */
static const uint8_t *find_attr(const struct nlmsghdr *req, uint32_t fixed, uint16_t type, uint32_t want) {
    const uint8_t *base = (const uint8_t *)req;
    uint32_t at = NLMSG_HDRLEN + NLMSG_ALIGN(fixed);
    while (at + sizeof(struct rtattr) <= req->nlmsg_len) {
        uint16_t len = (uint16_t)(base[at] | (base[at + 1u] << 8));
        uint16_t t = (uint16_t)((base[at + 2u] | (base[at + 3u] << 8)) & NLA_TYPE_MASK);
        if (len < sizeof(struct rtattr) || at + len > req->nlmsg_len) {
            return NULL;
        }
        if (t == type) {
            return len - sizeof(struct rtattr) == want ? base + at + sizeof(struct rtattr) : NULL;
        }
        at += RTA_ALIGN(len);
    }
    return NULL;
}

/* An IPv4 address as netlink carries it, network order. */
static ip4_t read_ip(const uint8_t *p) {
    return IP4(p[0], p[1], p[2], p[3]);
}

/* The mask of a prefix length, 1 to 32. */
static ip4_t mask_of(uint8_t len) {
    return len >= 32u ? 0xffffffffu : ~((1u << (32u - len)) - 1u);
}

/* What an interface index refers to: ours to change (eth0), not to be
 * changed (lo), or nothing. */
static int32_t check_index(uint32_t index) {
    if (index == NL_ETH_INDEX) {
        return KERR_OK;
    }
    return index == NL_LO_INDEX ? KERR_NOTSUP : KERR_NODEV;
}

/* RTM_NEWADDR and RTM_DELADDR: eth0's one IPv4 address. IFA_LOCAL is the
 * address on a point-to-point link and the same as IFA_ADDRESS elsewhere;
 * ip(8) sends both, ifconfig one, so either is taken. */
static int32_t change_addr(struct netif *nif, const struct nlmsghdr *req) {
    struct ifaddrmsg m;
    const uint8_t *a;
    int32_t rc;
    if (!fixed_part(req, &m, sizeof m)) {
        return KERR_INVAL;
    }
    if (m.ifa_family != NL_FAMILY_INET) {
        return KERR_NOTSUP; /* IPv6 here is the link-local address alone */
    }
    if ((rc = check_index(m.ifa_index)) != KERR_OK) {
        return rc;
    }
    a = find_attr(req, sizeof m, IFA_LOCAL, 4u);
    a = a != NULL ? a : find_attr(req, sizeof m, IFA_ADDRESS, 4u);
    if (a == NULL || m.ifa_prefixlen == 0u || m.ifa_prefixlen > 32u) {
        return KERR_INVAL;
    }
    if (req->nlmsg_type == RTM_NEWADDR) {
        return net_set_address(nif, read_ip(a), mask_of(m.ifa_prefixlen));
    }
    rc = net_clear_address(nif, read_ip(a));
    return rc == KERR_NOENT ? NL_EADDRNOTAVAIL : rc;
}

/* A route request this kernel cannot express: another family or table, a
 * source prefix, a type other than unicast, or an output interface other
 * than eth0. KERR_OK when the route is one it can. */
static int32_t route_shape(const struct nlmsghdr *req, const struct rtmsg *m) {
    const uint8_t *oif = find_attr(req, sizeof *m, RTA_OIF, 4u);
    bool unicast = m->rtm_type == RTN_UNICAST || (req->nlmsg_type == RTM_DELROUTE && m->rtm_type == 0u);
    if (m->rtm_family != NL_FAMILY_INET || m->rtm_src_len != 0u || !unicast ||
        (m->rtm_table != RT_TABLE_MAIN && m->rtm_table != RT_TABLE_UNSPEC)) {
        return KERR_NOTSUP;
    }
    if (m->rtm_dst_len > 32u) {
        return KERR_INVAL;
    }
    return oif != NULL ? check_index((uint32_t)(oif[0] | (oif[1] << 8) | (oif[2] << 16) | ((uint32_t)oif[3] << 24)))
                       : KERR_OK;
}

/* Whether the table already holds dst/mask (NLM_F_EXCL refuses it then). */
static bool route_exists(const struct netif *nif, ip4_t dst, ip4_t mask) {
    for (uint32_t i = 0; i < NET_ROUTES; i++) {
        const struct route *r = net_route_at(nif, i);
        if (r != NULL && r->dst == (dst & mask) && r->mask == mask) {
            return true;
        }
    }
    return false;
}

/* The default route is the interface's gateway, not a table entry. A new
 * one needs a gateway (an on-link default is not something this stack
 * routes); a delete naming a gateway must name the one there is. */
static int32_t change_default(struct netif *nif, const struct nlmsghdr *req, const uint8_t *gw) {
    if (req->nlmsg_type == RTM_DELROUTE) {
        if (nif->gateway == 0u || (gw != NULL && read_ip(gw) != nif->gateway)) {
            return NL_ESRCH;
        }
        return net_set_gateway(nif, 0u);
    }
    if (gw == NULL) {
        return KERR_NOTSUP;
    }
    if (nif->gateway != 0u && (req->nlmsg_flags & (NLM_F_EXCL | NLM_F_REPLACE)) == NLM_F_EXCL) {
        return KERR_EXIST;
    }
    return net_set_gateway(nif, read_ip(gw));
}

/* A prefix other than the default: the route table. A gateway must be on
 * the interface's subnet, or nothing could reach it. */
static int32_t change_prefix(struct netif *nif, const struct nlmsghdr *req, ip4_t dst, ip4_t mask,
                             const uint8_t *gw) {
    ip4_t via = gw != NULL ? read_ip(gw) : 0u;
    if (req->nlmsg_type == RTM_DELROUTE) {
        return net_route_del(nif, dst, mask) == KERR_OK ? KERR_OK : NL_ESRCH;
    }
    if (via != 0u && (nif->ip == 0u || (via & nif->mask) != (nif->ip & nif->mask))) {
        return KERR_NETUNREACH;
    }
    if ((req->nlmsg_flags & (NLM_F_EXCL | NLM_F_REPLACE)) == NLM_F_EXCL && route_exists(nif, dst, mask)) {
        return KERR_EXIST;
    }
    return net_route_add(nif, dst, mask, via);
}

/* RTM_NEWROUTE and RTM_DELROUTE. */
static int32_t change_route(struct netif *nif, const struct nlmsghdr *req) {
    struct rtmsg m;
    const uint8_t *dst, *gw;
    int32_t rc;
    if (!fixed_part(req, &m, sizeof m)) {
        return KERR_INVAL;
    }
    if ((rc = route_shape(req, &m)) != KERR_OK) {
        return rc;
    }
    gw = find_attr(req, sizeof m, RTA_GATEWAY, 4u);
    if (m.rtm_dst_len == 0u) {
        return change_default(nif, req, gw);
    }
    dst = find_attr(req, sizeof m, RTA_DST, 4u);
    if (dst == NULL) {
        return KERR_INVAL;
    }
    return change_prefix(nif, req, read_ip(dst), mask_of(m.rtm_dst_len), gw);
}

bool netlink_is_change(uint16_t type) {
    return type == RTM_NEWADDR || type == RTM_DELADDR || type == RTM_NEWROUTE || type == RTM_DELROUTE;
}

int32_t netlink_change(struct netif *nif, const struct nlmsghdr *req) {
    if (nif == NULL || req == NULL || req->nlmsg_len < NLMSG_HDRLEN) {
        return KERR_INVAL;
    }
    if (req->nlmsg_type == RTM_NEWADDR || req->nlmsg_type == RTM_DELADDR) {
        return change_addr(nif, req);
    }
    if (req->nlmsg_type == RTM_NEWROUTE || req->nlmsg_type == RTM_DELROUTE) {
        return change_route(nif, req);
    }
    return KERR_NOTSUP;
}
