#include "kernel/netpolicy.h"

#include "core/console.h"
#include "core/errno.h"
#include "core/net/net_dhcpd.h"
#include "core/net/net_filter.h"
#include "core/net/net_share.h"
#include "kernel/net.h"
#include "kernel/procfs.h"
#include "kernel/proctext.h"
#include "kernel/uspace.h"

#define MAX_OUTPUTS 4u
#define PROTO_TCP   6u
#define PROTO_UDP   17u

/* What was written, read a word at a time. */
struct words {
    const char *text;
    uint32_t n, at;
};

static bool is_gap(char c) {
    return c == ' ' || c == '\n' || c == '\t' || c == ',';
}

/* The next word (spaces and commas part them); false at the end. */
static bool next_word(struct words *w, const char **word, uint32_t *len) {
    while (w->at < w->n && is_gap(w->text[w->at])) {
        w->at++;
    }
    *word = w->text + w->at;
    while (w->at < w->n && !is_gap(w->text[w->at])) {
        w->at++;
    }
    *len = (uint32_t)(w->text + w->at - *word);
    return *len != 0;
}

static bool word_is(const char *word, uint32_t len, const char *want) {
    uint32_t i = 0;
    while (i < len && want[i] != '\0' && word[i] == want[i]) {
        i++;
    }
    return i == len && want[i] == '\0';
}

static bool next_is(struct words *w, const char *want) {
    const char *word;
    uint32_t len;
    return next_word(w, &word, &len) && word_is(word, len, want);
}

static struct netif *next_link(struct words *w) {
    const char *word;
    uint32_t len;
    return next_word(w, &word, &len) ? knet_link_named(word, len) : NULL;
}

/* "from <input> to <output>[,<output>...]" */
static int start_sharing(struct words *w) {
    struct netif *uplink = next_link(w), *outputs[MAX_OUTPUTS];
    const char *word;
    uint32_t len, n = 0;
    if (uplink == NULL || !next_is(w, "to")) {
        return KERR_INVAL;
    }
    while (next_word(w, &word, &len)) {
        if (n == MAX_OUTPUTS || (outputs[n] = knet_link_named(word, len)) == NULL) {
            return KERR_INVAL;
        }
        n++;
    }
    return knet_share_start(uplink, outputs, n);
}

int32_t netpolicy_sharing_written(const char *text, uint32_t n) {
    struct words w = {.text = text, .n = n};
    const char *word;
    uint32_t len;
    int rc = KERR_INVAL;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (!next_word(&w, &word, &len)) {
        return KERR_INVAL;
    }
    if (word_is(word, len, "off")) {
        knet_share_stop();
        rc = KERR_OK;
    } else if (word_is(word, len, "from")) {
        rc = start_sharing(&w);
    }
    return rc == KERR_OK ? (int32_t)n : rc;
}

static void put_address(struct text *t, ip4_t ip) {
    put(t, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255u, (ip >> 8) & 255u, ip & 255u);
}

static void put_output(struct text *t, const struct netif *l) {
    put(t, "output: %s ", l->name);
    put_address(t, l->ip);
    put(t, "/24 %s computers %u\n", l->no_carrier ? "no-link" : "link",
        l->dhcpd != NULL ? net_dhcpd_leases(l->dhcpd, l->now_ms) : 0u);
}

uint32_t netpolicy_sharing_file(char *out, uint32_t room) {
    struct text t = {.out = out, .room = room};
    const struct net_share *s = knet_share_state();
    const struct netif *first = knet_interface();
    put(&t, "sharing: %s\n", s->on ? "on" : "off");
    put(&t, "input: %s\n", s->on && s->uplink != NULL ? s->uplink->name : "-");
    for (const struct netif *l = first; l != NULL; l = l->link_next) {
        if (l->shares) {
            put_output(&t, l);
        }
    }
    put(&t, "interfaces:");
    for (const struct netif *l = first; l != NULL; l = l->link_next) {
        put(&t, " %s", l->name);
    }
    put(&t, "\nconversations: %u\npassed_out: %llu\npassed_in: %llu\nrefused: %llu\n",
        net_share_flows(s, first->now_ms), (unsigned long long)s->passed_out, (unsigned long long)s->passed_in,
        (unsigned long long)s->refused);
    return t.at;
}

/* A dotted address as a number; false for anything else. */
static bool read_address(const char *word, uint32_t len, ip4_t *out) {
    uint32_t part = 0, value = 0, digits = 0;
    ip4_t ip = 0;
    for (uint32_t i = 0; i <= len; i++) {
        if (i < len && word[i] >= '0' && word[i] <= '9' && digits < 3u) {
            value = value * 10u + (uint32_t)(word[i] - '0'), digits++;
        } else if ((i == len || word[i] == '.') && digits != 0 && value <= 255u && part < 4u) {
            ip = (ip << 8) | value, part++, value = 0, digits = 0;
        } else {
            return false;
        }
    }
    *out = ip;
    return part == 4u;
}

/* The gated interface; NULL when none is. */
static struct netif *gated_link(void) {
    for (struct netif *l = (struct netif *)(uintptr_t)knet_interface(); l != NULL; l = l->link_next) {
        if (l->gated) {
            return l;
        }
    }
    return NULL;
}

/* "on <interface>", "off", "admit <address>", "forget <address>" */
static int portal_command(struct words *w, const char *word, uint32_t len) {
    const char *arg;
    uint32_t arg_len;
    ip4_t computer;
    if (word_is(word, len, "off")) {
        return gated_link() != NULL ? knet_gate(gated_link(), false) : KERR_OK;
    }
    if (word_is(word, len, "on")) {
        return gated_link() != NULL ? KERR_BUSY : knet_gate(next_link(w), true);
    }
    if (!next_word(w, &arg, &arg_len) || !read_address(arg, arg_len, &computer) || gated_link() == NULL) {
        return KERR_INVAL;
    }
    if (word_is(word, len, "admit")) {
        return net_share_admit(knet_share_state(), computer) ? KERR_OK : KERR_NOSPC;
    }
    if (word_is(word, len, "forget")) {
        net_share_forget(knet_share_state(), computer);
        return KERR_OK;
    }
    return KERR_INVAL;
}

int32_t netpolicy_portal_written(const char *text, uint32_t n) {
    struct words w = {.text = text, .n = n};
    const char *word;
    uint32_t len;
    int rc;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (!next_word(&w, &word, &len)) {
        return KERR_INVAL;
    }
    rc = portal_command(&w, word, len);
    return rc == KERR_OK ? (int32_t)n : rc;
}

uint32_t netpolicy_portal_file(char *out, uint32_t room) {
    struct text t = {.out = out, .room = room};
    const struct net_share *s = knet_share_state();
    const struct netif *l = gated_link();
    put(&t, "portal: %s\ninterface: %s\naddress: ", l != NULL ? "on" : "off", l != NULL ? l->name : "-");
    put_address(&t, l != NULL ? l->ip : 0);
    put(&t, "\nadmitted:");
    for (uint32_t i = 0; i < SHARE_ADMITTED; i++) {
        if (s->admitted[i] != 0) {
            put(&t, " ");
            put_address(&t, s->admitted[i]);
        }
    }
    put(&t, "\nheld: %llu\n", (unsigned long long)s->held);
    return t.at;
}

/* A port, or a range "lo-hi", as decimal; false for anything else. */
static bool read_ports(const char *word, uint32_t len, uint16_t *lo, uint16_t *hi) {
    uint32_t v[2] = {0, 0}, part = 0, digits = 0;
    for (uint32_t i = 0; i < len; i++) {
        if (word[i] == '-' && part == 0 && digits != 0) {
            part = 1, digits = 0;
        } else if (word[i] >= '0' && word[i] <= '9' && (v[part] = v[part] * 10u + (uint32_t)(word[i] - '0')) <= 65535u) {
            digits++;
        } else {
            return false;
        }
    }
    *lo = (uint16_t)v[0];
    *hi = (uint16_t)(part == 1 ? v[1] : v[0]);
    return digits != 0;
}

/* "allow tcp|udp <port>[-<port>]" */
static int allow(struct words *w) {
    const char *word;
    uint32_t len;
    uint16_t lo, hi;
    uint8_t proto;
    if (!next_word(w, &word, &len)) {
        return KERR_INVAL;
    }
    proto = word_is(word, len, "tcp") ? PROTO_TCP : word_is(word, len, "udp") ? PROTO_UDP : 0u;
    if (proto == 0 || !next_word(w, &word, &len) || !read_ports(word, len, &lo, &hi)) {
        return KERR_INVAL;
    }
    return net_filter_allow(knet_filter(), proto, lo, hi);
}

static int set_ping(struct words *w) {
    const char *word;
    uint32_t len;
    if (!next_word(w, &word, &len) || (!word_is(word, len, "on") && !word_is(word, len, "off"))) {
        return KERR_INVAL;
    }
    knet_filter()->ping = word_is(word, len, "on");
    return KERR_OK;
}

static int firewall_command(struct words *w, const char *word, uint32_t len) {
    struct net_filter *f = knet_filter();
    if (word_is(word, len, "on") || word_is(word, len, "off")) {
        f->on = word_is(word, len, "on");
        return KERR_OK;
    }
    if (word_is(word, len, "clear")) {
        net_filter_clear(f);
        return KERR_OK;
    }
    if (word_is(word, len, "ping")) {
        return set_ping(w);
    }
    return word_is(word, len, "allow") ? allow(w) : KERR_INVAL;
}

int32_t netpolicy_firewall_written(const char *text, uint32_t n) {
    struct words w = {.text = text, .n = n};
    const char *word;
    uint32_t len;
    int rc;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (!next_word(&w, &word, &len)) {
        return KERR_INVAL;
    }
    rc = firewall_command(&w, word, len);
    return rc == KERR_OK ? (int32_t)n : rc;
}

uint32_t netpolicy_firewall_file(char *out, uint32_t room) {
    struct text t = {.out = out, .room = room};
    const struct net_filter *f = knet_filter();
    put(&t, "firewall: %s\nping: %s\n", f->on ? "on" : "off", f->ping ? "on" : "off");
    for (uint32_t i = 0; i < f->rules; i++) {
        const struct filter_rule *r = &f->rule[i];
        put(&t, "allow: %s %u", r->proto == PROTO_TCP ? "tcp" : "udp", r->lo);
        put(&t, r->hi != r->lo ? "-%u\n" : "\n", r->hi);
    }
    put(&t, "refused: %llu\n", (unsigned long long)f->refused);
    return t.at;
}

void netpolicy_install(void) {
    bool ok = procfs_add("/proc/net/portal", netpolicy_portal_file) == KERR_OK &&
              procfs_add_writer("/proc/net/portal", netpolicy_portal_written) == KERR_OK &&
              procfs_add("/proc/net/sharing", netpolicy_sharing_file) == KERR_OK &&
              procfs_add_writer("/proc/net/sharing", netpolicy_sharing_written) == KERR_OK &&
              procfs_add("/proc/net/firewall", netpolicy_firewall_file) == KERR_OK &&
              procfs_add_writer("/proc/net/firewall", netpolicy_firewall_written) == KERR_OK;
    if (!ok) {
        kprintf("netpolicy: /proc/net/sharing, /proc/net/portal or /proc/net/firewall not registered (the /proc table is full)\n");
    }
}
