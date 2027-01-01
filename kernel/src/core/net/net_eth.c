/* net_eth — Ethernet II framing and the stack's entry points. */
#include "core/errno.h"
#include "core/net/net_internal.h"

void net_init(struct netif *nif, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev,
              const struct net_events *events) {
    net_zero(nif, sizeof *nif);
    net_copy(nif->mac, mac, ETH_ALEN);
    nif->dev = *dev;
    nif->events = *events;
    nif->icmp_tokens = NET_ICMP_BURST;
    nif->stack = nif;
    net_copy(nif->name, "eth0", 5u);
    ipv6_init(nif);
}

void net_attach(struct netif *stack, struct netif *link, const char *name, const uint8_t mac[ETH_ALEN],
                const struct netdev_port *dev) {
    struct netif *last = stack;
    uint32_t n = 0;
    net_init(link, mac, dev, &stack->events);
    link->stack = stack;
    link->now_ms = stack->now_ms;
    while (name[n] != '\0' && n < NET_NAME_LEN - 1u) {
        link->name[n] = name[n];
        n++;
    }
    link->name[n] = '\0';
    while (last->link_next != NULL) {
        last = last->link_next;
    }
    last->link_next = link;
}

void net_rebind(struct netif *nif, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    net_copy(nif->mac, mac, ETH_ALEN);
    nif->dev = *dev;
    nif->ip = nif->mask = nif->gateway = nif->dns = 0;
    nif->lease_s = 0;
    nif->held6_len = 0;
    for (uint32_t i = 0; i < NET_HELD; i++) {
        nif->held_len[i] = 0;
    }
    net_zero(nif->arp, sizeof nif->arp);
    net_zero(nif->nd, sizeof nif->nd);
    net_zero(nif->route, sizeof nif->route);
    net_zero(&nif->dhcp, sizeof nif->dhcp);
    net_zero(nif->ip6_link_local, sizeof nif->ip6_link_local);
    ipv6_init(nif);
}

int eth_send(struct netif *nif, const uint8_t dst[ETH_ALEN], uint16_t type, uint32_t payload_len) {
    if (payload_len > ETH_MTU) {
        return KERR_INVAL;
    }
    net_copy(nif->tx, dst, ETH_ALEN);
    net_copy(nif->tx + ETH_ALEN, nif->mac, ETH_ALEN);
    put16(nif->tx + 12, type);
    nif->stats.tx_frames++;
    nif->stats.tx_bytes += ETH_HLEN + payload_len;
    return nif->dev.send(nif->dev.self, nif->tx, ETH_HLEN + payload_len);
}

/* Frames for us: our MAC, broadcast (DHCP and ARP need the latter), or a
 * multicast group's. */
static bool addressed_to_us(const struct netif *nif, const uint8_t *dst) {
    return mac_equal(dst, nif->mac) || mac_equal(dst, mac_broadcast) ||
           ipv6_wants_frame(nif, dst) || net_group_wants_frame(nif, dst);
}

void net_input(struct netif *nif, const uint8_t *frame, uint32_t len) {
    uint16_t type;
    nif->stats.rx_frames++;
    nif->stats.rx_bytes += len;
    if (frame == NULL || len < ETH_HLEN || len > ETH_FRAME_MAX) {
        nif->stats.drop_malformed++;
        return;
    }
    if (!addressed_to_us(nif, frame)) {
        nif->stats.drop_not_ours++;
        return;
    }
    type = get16(frame + 12);
    nif->stack->input_depth++;
    if (type == ETHERTYPE_ARP) {
        arp_input(nif, frame + ETH_HLEN, len - ETH_HLEN);
    } else if (type == ETHERTYPE_IPV4) {
        ipv4_input(nif, frame + ETH_HLEN, len - ETH_HLEN);
    } else if (type == ETHERTYPE_IPV6) {
        ipv6_input(nif, frame + ETH_HLEN, len - ETH_HLEN);
    } else {
        nif->stats.drop_not_ours++;
    }
    nif->stack->input_depth--;
    if (nif->stack->input_depth == 0) {
        ipv4_drain_loop(nif->stack);
    }
}

/* The ICMP bucket refills NET_ICMP_BURST tokens per second. */
static void refill_icmp(struct netif *nif) {
    if (nif->now_ms - nif->icmp_refill_ms >= 1000u) {
        nif->icmp_tokens = NET_ICMP_BURST;
        nif->icmp_refill_ms = nif->now_ms;
    }
}

uint64_t net_next_deadline_ms(const struct netif *nif) {
    uint64_t icmp = nif->icmp_tokens < NET_ICMP_BURST ? nif->icmp_refill_ms + 1000u : 0u;
    return net_sooner(net_sooner(dhcp_next_deadline_ms(nif), icmp), igmp_next_deadline_ms(nif));
}

void net_tick(struct netif *nif, uint64_t now_ms) {
    nif->now_ms = now_ms;
    refill_icmp(nif);
    dhcp_tick(nif);
    igmp_tick(nif);
}
