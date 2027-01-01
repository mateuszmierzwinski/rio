/* net_share — Internet connection sharing (plan K11.4): packets from the
 * computers on the shared interfaces pass out through one interface, the
 * uplink, under its address (RFC 3022 address and port translation), and
 * the answers find their way back. Nothing that was not asked for from
 * inside comes in. TCP, UDP and ping; a fragment is not passed. */
#ifndef MINIKERN_CORE_NET_NET_SHARE_H
#define MINIKERN_CORE_NET_NET_SHARE_H

#include "core/net/net.h"

#define SHARE_FLOWS      256u
#define SHARE_PORT_LO    16384u /* below the stack's own ephemeral ports */
#define SHARE_PORT_COUNT 16384u
#define SHARE_ADMITTED   32u /* computers admitted through a gated interface: as many as one interface is given addresses */

/* One conversation of an inside computer, and the port it wears outside. */
struct share_flow {
    uint8_t proto; /* 0: free */
    ip4_t inside_ip, remote_ip;
    uint16_t inside_port, remote_port, outside_port;
    struct netif *inside;
    uint64_t seen_ms;
};

struct net_share {
    bool on;
    struct netif *uplink;
    struct share_flow flow[SHARE_FLOWS];
    uint16_t next_port;
    uint64_t passed_out, passed_in, refused; /* refused: no room, or not a kind that is passed */
    ip4_t admitted[SHARE_ADMITTED];          /* 0: a free place */
    uint64_t held;                           /* packets of computers not yet admitted, dropped at a gated interface */
};

/* Names `share` as the stack's. Interfaces are shared by their `shares`. */
void net_share_attach(struct netif *stack, struct net_share *share);

/* A checked, unfragmented IPv4 packet that arrived on `nif`: true when it
 * was another computer's and was dealt with here (passed on, or dropped),
 * false when it is for this host's own protocols. */
bool net_share_takes(struct netif *nif, const uint8_t *p, uint32_t hlen, uint32_t total);

/* A gated interface (`gated` in its netif) passes nothing of a computer
 * that has not been admitted; what is for this host itself (its welcome
 * page, its name service) is not the gate's. Admitting one already admitted
 * is true; false when there is no room. Forgetting closes the gate to it
 * again; its conversations are left to run out. */
bool net_share_admit(struct net_share *share, ip4_t computer);
void net_share_forget(struct net_share *share, ip4_t computer);
void net_share_forget_all(struct net_share *share);
bool net_share_admitted(const struct net_share *share, ip4_t computer);

/* How many conversations are held now. */
uint32_t net_share_flows(const struct net_share *share, uint64_t now_ms);

#endif
