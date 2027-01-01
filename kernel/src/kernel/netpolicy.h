/* netpolicy — /proc/net/sharing and /proc/net/firewall (plan K11.4,
 * K11.5): how programs see and set Internet connection sharing and the
 * firewall. Root writes one command a write:
 *
 *   /proc/net/sharing    "from wlan0 to eth1"  "from eth0 to eth1,wlan0"  "off"
 *   /proc/net/firewall   "on"  "off"  "ping on"  "ping off"  "clear"
 *                        "allow tcp 22"  "allow udp 5000-5010"
 *
 * Reading either gives its state as "name: value" lines. Nothing here is
 * kept across a restart: /etc/rio's files are, and a service writes them
 * here at boot. */
#ifndef MINIKERN_KERNEL_NETPOLICY_H
#define MINIKERN_KERNEL_NETPOLICY_H

#include <stdint.h>

/* Registers both files; says which did not fit. */
void netpolicy_install(void);

/* The writers, for tests: what a write of `text` answers. */
int32_t netpolicy_sharing_written(const char *text, uint32_t n);
int32_t netpolicy_firewall_written(const char *text, uint32_t n);
uint32_t netpolicy_sharing_file(char *out, uint32_t room);

/* /proc/net/portal (plan E4.35): a shared interface gated for a welcome
 * page. Written, by root: "on <interface>", "off", "admit <address>",
 * "forget <address>". Read: whether it is on, the interface and its
 * address, who is admitted, and how many packets were held back. */
int32_t netpolicy_portal_written(const char *text, uint32_t n);
uint32_t netpolicy_portal_file(char *out, uint32_t room);
uint32_t netpolicy_firewall_file(char *out, uint32_t room);

#endif
