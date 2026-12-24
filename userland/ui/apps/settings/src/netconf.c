#include "netconf.h"

#include <stdio.h>
#include <string.h>

bool netconf_ipv4(const char *text, uint32_t *out) {
    uint32_t value = 0, part = 0, digits = 0, parts = 0;
    for (const char *p = text;; p++) {
        if (*p >= '0' && *p <= '9') {
            part = part * 10u + (uint32_t)(*p - '0');
            if (++digits > 3u || part > 255u) {
                return false;
            }
        } else if ((*p == '.' || *p == '\0') && digits != 0) {
            value = value << 8 | part, part = 0, digits = 0;
            if (++parts > 4u || (*p == '\0' && parts != 4u)) {
                return false;
            }
            if (*p == '\0') {
                *out = value;
                return true;
            }
        } else {
            return false;
        }
    }
}

/* Whether a mask's ones are all at its front, and it is neither none nor all. */
static bool is_a_netmask(uint32_t mask) {
    uint32_t holes = ~mask;
    return mask != 0 && holes != 0 && (holes & (holes + 1u)) == 0;
}

const char *netconf_fault(const struct netconf *c) {
    uint32_t address = 0, mask = 0, gateway = 0, dns = 0;
    if (!netconf_ipv4(c->address, &address)) {
        return "The address is not four numbers of 0 to 255.";
    }
    if (!netconf_ipv4(c->netmask, &mask) || !is_a_netmask(mask)) {
        return "The netmask is not one (as 255.255.255.0 is).";
    }
    if ((address & ~mask) == 0 || (address & ~mask) == ~mask) {
        return "The address is the network's own or its broadcast.";
    }
    if (!netconf_ipv4(c->gateway, &gateway) || (gateway & mask) != (address & mask) || gateway == address) {
        return "The gateway is not another address on this network.";
    }
    if (!netconf_ipv4(c->dns, &dns) || dns == 0) {
        return "The DNS server is not an address.";
    }
    return NULL;
}

const char *netconf_typed(const char *address, const char *netmask, const char *gateway, const char *dns,
                          struct netconf *out) {
    const char *const typed[] = {address, netmask, gateway, dns};
    char *const field[] = {out->address, out->netmask, out->gateway, out->dns};
    const char *fault;
    *out = (struct netconf){.manual = true};
    for (size_t i = 0; i < 4; i++) {
        size_t n = strlen(typed[i]);
        if (n < NETCONF_ADDRESS) { /* longer is left empty, and so found at fault below */
            memcpy(field[i], typed[i], n + 1u);
        }
    }
    fault = netconf_fault(out);
    if (fault != NULL) {
        *out = (struct netconf){0};
    }
    return fault;
}

/* The word of a line that begins at `from`, if it is an address, into out. */
static bool address_word(const char *from, char out[NETCONF_ADDRESS]) {
    size_t n = strspn(from, "0123456789.");
    char word[NETCONF_ADDRESS];
    uint32_t value;
    if (n == 0 || n >= NETCONF_ADDRESS || (from[n] != '\0' && from[n] != ' ' && from[n] != '\t' && from[n] != '\n')) {
        return false;
    }
    memcpy(word, from, n);
    word[n] = '\0';
    if (!netconf_ipv4(word, &value)) {
        return false;
    }
    memcpy(out, word, n + 1u);
    return true;
}

/* The address after `key` and blanks on the first line of text that begins
 * with key and a blank and has one there. */
static bool address_after(const char *text, const char *key, char out[NETCONF_ADDRESS]) {
    size_t k = strlen(key);
    for (const char *line = text; line != NULL && *line != '\0'; line = strchr(line, '\n'), line += line != NULL) {
        const char *after = line + k;
        if (strncmp(line, key, k) == 0 && (*after == ' ' || *after == '\t') &&
            address_word(after + strspn(after, " \t"), out)) {
            return true;
        }
    }
    return false;
}

bool netconf_gateway(const char *routes, char out[NETCONF_ADDRESS]) {
    return address_after(routes, "0.0.0.0", out);
}

bool netconf_nameserver(const char *resolv, char out[NETCONF_ADDRESS]) {
    return address_after(resolv, "nameserver", out);
}

/* One line `key=value` (no newline) applied to c, if it is one it knows and
 * the value fits; `manual` is noted apart, to be believed only at the end. */
static void apply(struct netconf *c, bool *manual, const char *line, size_t n) {
    static const char *const key[] = {"address", "netmask", "gateway", "dns"};
    char *const field[] = {c->address, c->netmask, c->gateway, c->dns};
    const char *eq = memchr(line, '=', n);
    size_t k = eq != NULL ? (size_t)(eq - line) : 0, v = eq != NULL ? n - k - 1u : 0;
    if (eq == NULL) {
        return;
    }
    if (k == 4 && memcmp(line, "mode", 4) == 0) {
        *manual = v == 6 && memcmp(eq + 1, "manual", 6) == 0;
    }
    for (size_t i = 0; i < 4; i++) {
        if (k == strlen(key[i]) && memcmp(line, key[i], k) == 0 && v < NETCONF_ADDRESS) {
            memcpy(field[i], eq + 1, v);
            field[i][v] = '\0';
        }
    }
}

struct netconf netconf_parse(const char *text, size_t n) {
    struct netconf c = {0};
    bool manual = false;
    size_t from = 0;
    n = n > NETCONF_BYTES ? NETCONF_BYTES : n;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || text[i] == '\n') {
            apply(&c, &manual, text + from, i - from);
            from = i + 1u;
        }
    }
    c.manual = manual && netconf_fault(&c) == NULL;
    return c;
}

size_t netconf_format(const struct netconf *c, char *out) {
    int n = snprintf(out, NETCONF_BYTES, "mode=%s\naddress=%s\nnetmask=%s\ngateway=%s\ndns=%s\n",
                     c->manual ? "manual" : "dhcp", c->address, c->netmask, c->gateway, c->dns);
    return n > 0 && (size_t)n < NETCONF_BYTES ? (size_t)n : 0;
}

bool netconf_name_ok(const char *name) {
    size_t n = strlen(name);
    if (n == 0 || n > NETCONF_NAME_MAX || name[0] == '-' || name[n - 1u] == '-') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char ch = name[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-')) {
            return false;
        }
    }
    return true;
}
