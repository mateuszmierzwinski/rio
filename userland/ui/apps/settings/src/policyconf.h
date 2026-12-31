/* policyconf — what System Settings' Internet Sharing and Firewall views
 * read and write (plan E4.33, E4.34): the two small files rio-network puts
 * in force (now, and at each start), and what the kernel says of both in
 * /proc/net. One `key=value` a line:
 *
 *   /etc/rio/sharing.conf     sharing=on          or off
 *                             input=wlan0         where the Internet comes from
 *                             outputs=eth1,eth0   the interfaces it is shared to
 *
 *   /etc/rio/firewall.conf    firewall=on         or off
 *                             ping=on             or off
 *                             allow=tcp 22        one line an open port or range
 *                             allow=udp 5000-5010
 *
 * The files are anybody's to have written, and rio-network hands their
 * words to the kernel: an interface's name is letters and digits only, a
 * port a number of 1..65535, and a line that is neither is left out. Pure. */
#ifndef RIO_SETTINGS_POLICYCONF_H
#define RIO_SETTINGS_POLICYCONF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHARING_CONF_PATH "/etc/rio/sharing.conf"
#define FIREWALL_CONF_PATH "/etc/rio/firewall.conf"
#define SHARING_PROC_PATH "/proc/net/sharing"
#define FIREWALL_PROC_PATH "/proc/net/firewall"
#define POLICY_LINKS 4u
#define POLICY_NAME 8u /* "wlan0" and its NUL, as the kernel's names are */
#define POLICY_RULES 32u
#define POLICY_BYTES 1024u
#define POLICY_LINE 96u

struct sharingconf {
    bool on;
    char input[POLICY_NAME];
    char output[POLICY_LINKS][POLICY_NAME];
    uint32_t outputs;
};

/* One shared interface as the kernel reports it. */
struct sharing_output {
    char name[POLICY_NAME];
    char address[20];
    bool link;
    uint32_t computers;
};

struct sharingstat {
    bool known; /* the kernel has the file */
    bool on;
    char input[POLICY_NAME];
    char link[POLICY_LINKS][POLICY_NAME]; /* every interface there is */
    uint32_t links;
    struct sharing_output output[POLICY_LINKS];
    uint32_t outputs;
    uint32_t conversations;
    uint64_t passed_out, passed_in;
};

struct fwrule {
    bool udp;
    uint16_t lo, hi;
};

struct firewallconf {
    bool on, ping;
    struct fwrule rule[POLICY_RULES];
    uint32_t rules;
};

/* Whether `name` may be an interface's: 1..7 lower-case letters and digits. */
bool policy_name_ok(const char *name);

/* An interface as a person knows it: "Ethernet (eth0)", "Wi-Fi (wlan0)". */
void policy_link_title(const char *name, char *out, size_t room);

struct sharingconf sharingconf_parse(const char *text, size_t n);
size_t sharingconf_format(const struct sharingconf *c, char *out);
bool sharingconf_shares_to(const struct sharingconf *c, const char *name);
/* `name` among the outputs or not; false when there is no room for it. */
bool sharingconf_set_output(struct sharingconf *c, const char *name, bool shared);
/* NULL, or why this cannot be switched on, in words for the person. */
const char *sharingconf_fault(const struct sharingconf *c);

struct sharingstat sharingstat_parse(const char *text, size_t n);

/* The firewall as it is when no file says: off, ping answered, SSH open. */
struct firewallconf firewallconf_default(void);
struct firewallconf firewallconf_parse(const char *text, size_t n);
size_t firewallconf_format(const struct firewallconf *c, char *out);
/* A port or a range a person typed ("22", "5000-5010") into *rule's lo and
 * hi; false for anything else. */
bool fwrule_typed(const char *text, struct fwrule *rule);
bool firewallconf_add(struct firewallconf *c, const struct fwrule *rule);
void firewallconf_remove(struct firewallconf *c, uint32_t at);
/* A rule as a line of the list: "TCP 22  (SSH)". */
void fwrule_line(const struct fwrule *rule, char *out, size_t room);
/* The "refused: N" count of the kernel's firewall file; 0 without one. */
uint64_t firewall_refused(const char *text);

#endif
