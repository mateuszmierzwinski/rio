/* net_icmp — ping sockets' half of ICMP: echo identifiers bound to
 * handlers, as UDP ports are, and echo requests sent on a program's behalf.
 *
 * The stack, not the program, writes the identifier and the checksum. A
 * program choosing its own identifier could take another's replies, and
 * one computing its own checksum is one that can be made to get it wrong;
 * Linux's ping sockets keep both for the same reasons. */
#include "core/errno.h"
#include "core/net/net_internal.h"

#define ICMP_ECHO_REQUEST_TYPE 8u
#define ICMP_HEADER 8u
#define ICMP6_ECHO_REQUEST_TYPE 128u
#define IPPROTO_ICMPV6_NUM 58u

/* The slot holding id, or -1. */
static int find_id(const struct netif *link, uint16_t id) {
    const struct netif *nif = link->stack;
    for (uint32_t i = 0; i < NET_ICMP_IDS; i++) {
        if (nif->icmp[i].receive != NULL && nif->icmp_id[i] == id) {
            return (int)i;
        }
    }
    return -1;
}

int net_icmp_bind(struct netif *nif, uint16_t id, const struct icmp_handler *h) {
    if (id == 0 || h == NULL || h->receive == NULL) {
        return KERR_INVAL;
    }
    if (find_id(nif, id) >= 0) {
        return KERR_EXIST;
    }
    nif = nif->stack;
    for (uint32_t i = 0; i < NET_ICMP_IDS; i++) {
        if (nif->icmp[i].receive == NULL) {
            nif->icmp_id[i] = id;
            nif->icmp[i] = *h;
            return KERR_OK;
        }
    }
    return KERR_NOMEM;
}

void net_icmp_unbind(struct netif *nif, uint16_t id) {
    int slot = find_id(nif, id);
    nif = nif->stack;
    if (slot >= 0) {
        nif->icmp[slot] = (struct icmp_handler){0};
        nif->icmp_id[slot] = 0;
    }
}

int net_icmp_echo(struct netif *nif, ip4_t dst, uint16_t id, const uint8_t *msg, uint32_t len) {
    uint8_t *r;
    nif = net_way_out(nif, 0, dst);
    r = TX_L4(nif);
    if (msg == NULL || len < ICMP_HEADER || len > NET_ICMP_MAX || msg[0] != ICMP_ECHO_REQUEST_TYPE ||
        msg[1] != 0 || find_id(nif, id) < 0) {
        return KERR_INVAL;
    }
    if (ipv4_is_broadcast(nif, dst) || (dst >> 28) == 0xeu) {
        return KERR_ACCES; /* broadcast or multicast: every host would answer */
    }
    net_copy(r, msg, len);
    put16(r + 2, 0);
    put16(r + 4, id);
    put16(r + 2, net_checksum(r, len, 0));
    return ipv4_send(nif, dst, IPPROTO_ICMP, len);
}

bool icmp_deliver_reply(struct netif *nif, const struct icmp_origin *from, const uint8_t *p, uint32_t len) {
    int slot = find_id(nif, get16(p + 4));
    if (slot < 0) {
        return false;
    }
    nif->stack->icmp[slot].receive(nif->stack->icmp[slot].self, from, p, len);
    return true;
}

int net_icmp6_echo(struct netif *nif, const uint8_t dst[16], uint16_t id, const uint8_t *msg, uint32_t len) {
    uint8_t *r = net_l4_buffer6(nif);
    if (msg == NULL || dst == NULL || len < ICMP_HEADER || len > NET_ICMP_MAX || msg[0] != ICMP6_ECHO_REQUEST_TYPE || len > NET_L4_MAX6 ||
        msg[1] != 0 || find_id(nif, id) < 0) {
        return KERR_INVAL;
    }
    if (dst[0] == 0xffu) {
        return KERR_ACCES; /* multicast: every host on the link would answer */
    }
    net_copy(r, msg, len);
    put16(r + 2, 0); /* net_ip6_send fills it over the pseudo-header */
    put16(r + 4, id);
    return net_ip6_send(nif, dst, IPPROTO_ICMPV6_NUM, len);
}
