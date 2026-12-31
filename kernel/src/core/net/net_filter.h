/* net_filter — the firewall (plan K11.5): what may come in from the
 * network to this host. With it on, a new TCP connection or a datagram is
 * taken only for a port a rule allows; answers to what this host itself
 * started always come back, and so does everything on an interface it
 * shares its connection with (those computers are its own side). What the
 * host sends is never hindered. */
#ifndef MINIKERN_CORE_NET_NET_FILTER_H
#define MINIKERN_CORE_NET_NET_FILTER_H

#include "core/net/net.h"

#define FILTER_RULES   32u
#define FILTER_ANSWERS 64u

/* Ports lo..hi of one protocol (6 TCP, 17 UDP) are open. */
struct filter_rule {
    uint8_t proto;
    uint16_t lo, hi;
};

/* A datagram this host sent: its answer is let in for a while. */
struct filter_answer {
    ip4_t remote;
    uint16_t remote_port, local_port;
    uint64_t sent_ms;
};

struct net_filter {
    bool on;
    bool ping; /* echo requests are answered */
    struct filter_rule rule[FILTER_RULES];
    uint32_t rules;
    struct filter_answer answer[FILTER_ANSWERS];
    uint32_t next_answer;
    uint64_t refused;
};

void net_filter_attach(struct netif *stack, struct net_filter *filter);

/* KERR_NOSPC when the table is full, KERR_INVAL for a protocol that is not
 * TCP or UDP or a range the wrong way round. */
int net_filter_allow(struct net_filter *f, uint8_t proto, uint16_t lo, uint16_t hi);
void net_filter_clear(struct net_filter *f);

/* Whether a packet for this host that arrived on `nif` (header checked,
 * `hlen` its length, `total` the packet's) may go up to its protocol. */
bool net_filter_admits(struct netif *nif, const uint8_t *p, uint32_t hlen, uint32_t total);

/* The same for an IPv6 packet's payload (`next` its protocol). A datagram
 * comes in over IPv6 only for an open port: answers are not followed there. */
bool net_filter_admits6(struct netif *nif, uint8_t next, const uint8_t *l4, uint32_t len);

/* Told of every datagram this host sends, so its answer is known. */
void net_filter_sent_udp(struct netif *nif, ip4_t remote, uint16_t local_port, uint16_t remote_port);

#endif
