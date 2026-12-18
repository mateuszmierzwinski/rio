/* net_config — the interface's address and default gateway set by hand:
 * what `ifconfig eth0 a.b.c.d` and `route add default gw` reach through
 * netlink. DHCP sets the same fields from a lease (net_dhcp.c); a hand-set
 * address stops the client, so the next renewal cannot undo it. */
#include "core/errno.h"
#include "core/net/net.h"

/* An address one host may hold: not 0.0.0.0/8, loopback, multicast, class
 * E or the limited broadcast. */
static bool assignable(ip4_t ip) {
    uint32_t first = ip >> 24;
    return first != 0u && first != 127u && first < 224u;
}

/* Whether ip is its subnet's network or broadcast address, which no host
 * holds. /31 and /32 have neither (RFC 3021). */
static bool is_subnet_edge(ip4_t ip, ip4_t mask) {
    if (mask == 0xffffffffu || mask == 0xfffffffeu) {
        return false;
    }
    return (ip & ~mask) == 0u || (ip & ~mask) == ~mask;
}

int net_set_address(struct netif *nif, ip4_t ip, ip4_t mask) {
    if (nif == NULL || !assignable(ip) || mask == 0u || !net_mask_is_contiguous(mask) || is_subnet_edge(ip, mask)) {
        return KERR_INVAL;
    }
    nif->dhcp.state = DHCP_OFF;
    nif->lease_s = 0; /* nothing granted it, so nothing expires */
    nif->ip = ip;
    nif->mask = mask;
    if ((nif->gateway & mask) != (ip & mask) || nif->gateway == ip) {
        nif->gateway = 0;
    }
    return KERR_OK;
}

int net_clear_address(struct netif *nif, ip4_t ip) {
    if (nif == NULL || nif->ip == 0u || ip != nif->ip) {
        return KERR_NOENT;
    }
    nif->dhcp.state = DHCP_OFF;
    nif->ip = 0;
    nif->gateway = 0;
    return KERR_OK;
}

int net_set_gateway(struct netif *nif, ip4_t gateway) {
    if (nif == NULL) {
        return KERR_INVAL;
    }
    if (gateway != 0u && (nif->ip == 0u || (gateway & nif->mask) != (nif->ip & nif->mask) || gateway == nif->ip ||
                          is_subnet_edge(gateway, nif->mask))) {
        return KERR_NETUNREACH;
    }
    nif->gateway = gateway;
    return KERR_OK;
}
