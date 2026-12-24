/* netconf — how this computer is to get its address: the small text file
 * System Settings' Network view writes and rio-network applies (now, and at
 * each start). One `key=value` a line:
 *
 *   mode=dhcp        or manual
 *   address=192.168.86.20
 *   netmask=255.255.255.0
 *   gateway=192.168.86.1
 *   dns=192.168.86.1
 *
 * The file is anybody's to have written, and what a person types into the
 * view's fields is no better: an address that is not four numbers of 0..255,
 * a netmask whose ones are not all at the front, a gateway outside the
 * address's own network are refused, and a manual setting with one of them
 * wrong is not a setting at all. Pure. */
#ifndef RIO_SETTINGS_NETCONF_H
#define RIO_SETTINGS_NETCONF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NETCONF_PATH "/etc/rio/network.conf"
#define NETCONF_BYTES 256u
#define NETCONF_ADDRESS 16u /* "255.255.255.255" and its NUL */
#define NETCONF_NAME_MAX 63u /* a computer's name: one label of a host name */

struct netconf {
    bool manual;
    char address[NETCONF_ADDRESS];
    char netmask[NETCONF_ADDRESS];
    char gateway[NETCONF_ADDRESS];
    char dns[NETCONF_ADDRESS];
};

/* A dotted IPv4 address, exactly: four decimal numbers of 0..255 with dots
 * between, nothing before or after. Its value into *out (host order). */
bool netconf_ipv4(const char *text, uint32_t *out);

/* What is wrong with a manual setting, in words for the person, or NULL
 * when it can be applied: every field an address, the netmask a netmask,
 * the address not the network's own or its broadcast, the gateway on the
 * address's network and not the address itself. */
const char *netconf_fault(const struct netconf *c);

/* A manual setting made of what a person typed in the four fields, into
 * *out: NULL, or what is wrong with it (netconf_fault; text too long for an
 * address is not cut to make one), and *out is then empty. */
const char *netconf_typed(const char *address, const char *netmask, const char *gateway, const char *dns,
                          struct netconf *out);

/* The default route's gateway in `route -n`'s table (the line whose
 * destination is 0.0.0.0), into out; false when there is none. */
bool netconf_gateway(const char *routes, char out[NETCONF_ADDRESS]);

/* The first name server of a resolv.conf, into out; false without one. */
bool netconf_nameserver(const char *resolv, char out[NETCONF_ADDRESS]);

/* The settings in n bytes of text; DHCP for anything it cannot make a
 * whole, faultless manual setting of. */
struct netconf netconf_parse(const char *text, size_t n);

/* The file's text for c, into out (room NETCONF_BYTES): its length. */
size_t netconf_format(const struct netconf *c, char *out);

/* Whether `name` may be a computer's name: 1..63 letters, digits and
 * hyphens, not beginning or ending with a hyphen. */
bool netconf_name_ok(const char *name);

#endif
