/* netlink_change — the route family's write requests: an address and a
 * route added or taken away (RTM_NEWADDR, RTM_DELADDR, RTM_NEWROUTE,
 * RTM_DELROUTE), what `ifconfig` and `route` send to change the network.
 *
 * Kept apart from the socket (sock_netlink.c) so the parser of these
 * untrusted messages is tested on the host against a plain netif. The caller
 * checks the right to change anything (CAP_NET_ADMIN) first. */
#ifndef KERNEL_NETLINK_CHANGE_H
#define KERNEL_NETLINK_CHANGE_H

#include <stdbool.h>

#include "core/net/net.h"
#include "kernel/netlink.h"

/* Whether a message type is one netlink_change applies. */
bool netlink_is_change(uint16_t type);

/* Applies one request to nif: KERR_OK, or the negative errno netlink's
 * NLMSG_ERROR carries back (EINVAL for a malformed one, EOPNOTSUPP for what
 * this kernel does not do, the stack's own refusal otherwise). req's
 * nlmsg_len must already be checked against the bytes the caller holds. */
int32_t netlink_change(struct netif *nif, const struct nlmsghdr *req);

#endif
