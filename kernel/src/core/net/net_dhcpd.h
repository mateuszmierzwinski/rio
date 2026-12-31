/* net_dhcpd — the address giver of a shared interface (plan K11.4): a
 * small DHCP server (RFC 2131) for the computers plugged into it. It hands
 * out a run of addresses of the interface's own network, names the
 * interface as their gateway and the resolver it was told. */
#ifndef MINIKERN_CORE_NET_NET_DHCPD_H
#define MINIKERN_CORE_NET_NET_DHCPD_H

#include "core/net/net.h"

#define DHCPD_LEASES 32u

struct dhcpd_lease {
    uint8_t mac[ETH_ALEN];
    uint64_t until_ms; /* 0: free */
};

struct net_dhcpd {
    bool on;
    ip4_t first;      /* lease i is first + i */
    ip4_t dns;        /* the resolver the computers are told; 0 for none */
    uint32_t lease_s;
    struct dhcpd_lease lease[DHCPD_LEASES];
    uint32_t given;
};

/* A datagram for port 67 that arrived on `nif`, whose giver is on. */
void net_dhcpd_input(struct netif *nif, const struct udp_datagram *d);

/* How many addresses are out now. */
uint32_t net_dhcpd_leases(const struct net_dhcpd *g, uint64_t now_ms);

#endif
