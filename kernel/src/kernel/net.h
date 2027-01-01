/* net (kernel) — the one network interface, wired up: frames from the
 * device's interrupt into the stack (core/net), the stack's 10 ms tick from
 * the timer, address configuration by DHCP at boot, a ping of the gateway
 * to prove the path, and the RFC 862 UDP echo service on port 7. */
#ifndef MINIKERN_KERNEL_NET_H
#define MINIKERN_KERNEL_NET_H

#include <stdint.h>

#include "core/net/net.h"
#include "core/ports.h"

#define NET_ECHO_PORT 7u

/* **The Wi-Fi adapter joined a network** (plan K11.3): that network is an
 * interface of its own, "wlan0", beside the wired ports and under the same
 * sockets, preferred after any wire. It asks its network for an address by
 * DHCP; with `keep_address`, and while the first port has no cable, it
 * holds the computer's set address instead (the boot options', a manual
 * one) and tells the neighbours, so a computer with no wire answers where
 * it always did. The sink is where the adapter hands its frames. */
struct frame_sink knet_carry_over(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev, bool keep_address);

/* The adapter left its network: wlan0 holds nothing, and a set address it
 * held is the first port's again. Nothing when it was in none. */
void knet_carry_back(void);

/* A shared interface made gated, or open again (plan E4.35): while gated
 * its computers reach only this host until each is admitted
 * (net_share_admit), and are given this host as their resolver. Whoever
 * was admitted is forgotten at each change. KERR_INVAL for an interface
 * that is not shared. */
int knet_gate(struct netif *l, bool on);

/* The Wi-Fi adapter is an access point (plan K11.6): wlan0 carries a
 * network of this computer's own, asks nobody for an address, and may be
 * an output of Internet sharing, which gives it its address and its
 * stations theirs. knet_carry_back ends it. */
struct frame_sink knet_serve_over(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev);

/* A cable came into the first port or left it. In: it is the preferred
 * wire, and takes the set address back from wlan0, or asks by DHCP. Out:
 * nothing leaves by it; the set address goes to wlan0 when that may hold
 * it, a leased one is forgotten. */
void knet_first_cable(bool in);

/* **The second wired port** (plan K11.1): one more interface, "eth1", over
 * its own device, beside the first and under the same sockets. It has no
 * address until a cable is in. Returns the sink its driver hands frames to.
 * Once, after `knet_init`. */
struct frame_sink knet_add_second(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev);

/* A cable came into the second port (it is the preferred wire, and the
 * network there is asked for an address by DHCP) or left it (its address, neighbours and routes are
 * forgotten). Nothing when there is no second port. */
void knet_second_cable(bool in);

/* The second port's interface, or NULL when there is none. */
struct netif *knet_second(void);

/* The resolver programs are told: the preferred interface's among those
 * that have a link and name one. 0 for none. */
ip4_t knet_resolver(void);

/* **Internet connection sharing** (plan K11.4): the computers on each of
 * `outputs` reach the world through `uplink` under its address. Each output
 * becomes a network of its own (10.42.<n>.0/24, this host at .1) where this
 * host gives addresses; whatever it held before is dropped. KERR_INVAL for
 * no output or the uplink among them, KERR_NOSYS for the Wi-Fi adapter as
 * an output (it is no access point yet), KERR_BUSY for an output that holds
 * a leased address (it is plugged into a network that gives addresses
 * already). Replaces any sharing in force. */
struct net_share;
struct net_filter;
int knet_share_start(struct netif *uplink, struct netif *const outputs[], uint32_t n);

/* Sharing ended: the outputs are ordinary interfaces again and look for
 * their networks. Nothing when it was off. */
void knet_share_stop(void);

/* The sharing state and the firewall, for whoever reports or sets them. */
struct net_share *knet_share_state(void);
struct net_filter *knet_filter(void);

/* The interface called `name` (`len` characters), or NULL. */
struct netif *knet_link_named(const char *name, uint32_t len);

/* Creates the interface over dev with mac. Returns the sink the device
 * driver must deliver received frames to. */
struct frame_sink knet_init(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev);

/* Runs the stack's timers. Called from the timer tick, and from any loop
 * that is waiting for the network to do something. */
void knet_tick(void);

/* Whether the stack's tick follows its deadlines (the default) or runs every
 * 10 ms (false: `minikern.netbeat`, the control). Before `knet_start`. */
void knet_set_tickless(bool on);

/* Starts DHCP and the tick (once the device is up). */
void knet_start(uint32_t xid);

/* Starts the stack with no network card, if nothing has started it: sockets
 * work over loopback and anything further is ENETUNREACH. Without it the
 * first socket call read through null pointers in the kernel. True when it
 * started the stack (no card had): the caller may then give it the address
 * the boot options set, which stays the computer's when another device
 * (the Wi-Fi adapter) comes to carry the network. */
bool knet_start_alone(void);

/* Brings the interface up with an address given rather than asked for, and
 * starts no DHCP client at all.
 *
 * A board on a segment with no DHCP server is not a strange case: two
 * machines on a cable with nothing else between them have no server, and
 * that is exactly how the netboot test proves discovery between two guests
 * rather than through an emulator's NAT. prefix is the mask's length;
 * gateway may be 0, which means nothing is routed off the segment. */
void knet_start_static(ip4_t addr, uint32_t prefix, ip4_t gateway, ip4_t dns);

/* Waits, with interrupts open, until DHCP has given the interface an
 * address. KERR_OK, or KERR_TIMEDOUT after timeout_ms.
 *
 * Anything that dials out at boot must call this first: the network comes
 * up in the background, so without it the first SYN leaves with no source
 * address and is never answered (CLAUDE.md §10). */
int knet_wait_address(uint32_t timeout_ms);

/* The interface, for later layers (sockets). */
struct netif *knet_interface(void);

/* The TCP stack running on it. */
struct tcp_stack *knet_tcp(void);

/* Prints the interface and TCP counters (minikern.netstat=1). */
void knet_report(void);

/* The stack's packet and drop counters alone, for the end-of-boot report,
 * which reads them after the program's traffic rather than before it. */
void knet_report_counters(void);

/* Polls the device (`poll`, or virtio's when NULL) and runs the stack's
 * timers **holding the kernel lock** — taken here when this hart does not
 * already hold it. The stack belongs to the lock's holder: a boot-time loop
 * that polled without it raced another hart's housekeeping beat polling the
 * same ring (`dwmac: … overlapping polls`). */
void knet_poll_locked(void (*poll)(void));

/* What `knet_report` adds about the device underneath — the composition
 * root's to install, since this layer does not know which device it is. */
void knet_set_device_report(void (*report)(void));

#endif
