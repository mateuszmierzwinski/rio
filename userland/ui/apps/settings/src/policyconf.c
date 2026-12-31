#include "policyconf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool policy_name_ok(const char *name) {
    size_t n = strlen(name);
    if (n == 0 || n >= POLICY_NAME) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9'))) {
            return false;
        }
    }
    return true;
}

void policy_link_title(const char *name, char *out, size_t room) {
    const char *kind = strncmp(name, "wlan", 4) == 0 ? "Wi-Fi" : (strncmp(name, "eth", 3) == 0 ? "Ethernet" : "Network");
    snprintf(out, room, "%s (%s)", kind, name);
}

/* The next line of text[0..n) from *at, copied into line (cut to its room)
 * without its end; false when there is no more. */
static bool next_line(const char *text, size_t n, size_t *at, char *line, size_t room) {
    size_t len = 0;
    if (*at >= n) {
        return false;
    }
    while (*at < n && text[*at] != '\n') {
        if (len + 1 < room) {
            line[len++] = text[*at];
        }
        (*at)++;
    }
    *at += *at < n ? 1 : 0;
    line[len] = '\0';
    return true;
}

/* The value of a "key=value" or "key: value" line when its key is `key`. */
static const char *value_of(const char *line, const char *key, char sep) {
    size_t k = strlen(key);
    if (strncmp(line, key, k) != 0 || line[k] != sep) {
        return NULL;
    }
    line += k + 1;
    while (*line == ' ') {
        line++;
    }
    return line;
}

/* The comma- or space-parted names of `list` that may be interfaces, into
 * out; how many. */
static uint32_t names_of(const char *list, char out[POLICY_LINKS][POLICY_NAME]) {
    uint32_t count = 0;
    char word[POLICY_NAME * 2];
    while (*list != '\0' && count < POLICY_LINKS) {
        size_t len = strcspn(list, ", ");
        snprintf(word, sizeof word, "%.*s", (int)(len < sizeof word - 1 ? len : sizeof word - 1), list);
        if (len < sizeof word && policy_name_ok(word)) {
            snprintf(out[count++], POLICY_NAME, "%s", word);
        }
        list += len + strspn(list + len, ", ");
    }
    return count;
}

struct sharingconf sharingconf_parse(const char *text, size_t n) {
    struct sharingconf c = {0};
    char line[POLICY_LINE];
    const char *v;
    for (size_t at = 0; next_line(text, n, &at, line, sizeof line);) {
        if ((v = value_of(line, "sharing", '=')) != NULL) {
            c.on = strcmp(v, "on") == 0;
        } else if ((v = value_of(line, "input", '=')) != NULL && policy_name_ok(v)) {
            snprintf(c.input, sizeof c.input, "%s", v);
        } else if ((v = value_of(line, "outputs", '=')) != NULL) {
            c.outputs = names_of(v, c.output);
        }
    }
    (void)sharingconf_set_output(&c, c.input, false);
    return c;
}

size_t sharingconf_format(const struct sharingconf *c, char *out) {
    size_t at = (size_t)snprintf(out, POLICY_BYTES, "sharing=%s\ninput=%s\noutputs=", c->on ? "on" : "off", c->input);
    for (uint32_t i = 0; i < c->outputs; i++) {
        at += (size_t)snprintf(out + at, POLICY_BYTES - at, "%s%s", i != 0 ? "," : "", c->output[i]);
    }
    at += (size_t)snprintf(out + at, POLICY_BYTES - at, "\n");
    return at;
}

bool sharingconf_shares_to(const struct sharingconf *c, const char *name) {
    for (uint32_t i = 0; i < c->outputs; i++) {
        if (strcmp(c->output[i], name) == 0) {
            return true;
        }
    }
    return false;
}

bool sharingconf_set_output(struct sharingconf *c, const char *name, bool shared) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < c->outputs; i++) {
        if (strcmp(c->output[i], name) != 0) {
            memmove(c->output[kept++], c->output[i], POLICY_NAME);
        }
    }
    c->outputs = kept;
    if (!shared) {
        return true;
    }
    if (!policy_name_ok(name) || c->outputs == POLICY_LINKS) {
        return false;
    }
    snprintf(c->output[c->outputs++], POLICY_NAME, "%s", name);
    return true;
}

const char *sharingconf_fault(const struct sharingconf *c) {
    if (c->input[0] == '\0') {
        return "Choose where the Internet comes from first.";
    }
    if (c->outputs == 0) {
        return "Choose at least one interface to share to first.";
    }
    return NULL;
}

/* "output: eth1 10.42.2.1/24 link computers 1" */
static void read_output(const char *v, struct sharingstat *s) {
    struct sharing_output *o = &s->output[s->outputs];
    char link[12] = "";
    if (s->outputs < POLICY_LINKS &&
        sscanf(v, "%7s %19s %11s computers %u", o->name, o->address, link, &o->computers) == 4) {
        o->link = strcmp(link, "link") == 0;
        s->outputs++;
    }
}

struct sharingstat sharingstat_parse(const char *text, size_t n) {
    struct sharingstat s = {0};
    char line[POLICY_LINE];
    const char *v;
    for (size_t at = 0; next_line(text, n, &at, line, sizeof line);) {
        if ((v = value_of(line, "sharing", ':')) != NULL) {
            s.known = true, s.on = strcmp(v, "on") == 0;
        } else if ((v = value_of(line, "input", ':')) != NULL && policy_name_ok(v)) {
            snprintf(s.input, sizeof s.input, "%s", v);
        } else if ((v = value_of(line, "interfaces", ':')) != NULL) {
            s.links = names_of(v, s.link);
        } else if ((v = value_of(line, "output", ':')) != NULL) {
            read_output(v, &s);
        } else if ((v = value_of(line, "conversations", ':')) != NULL) {
            s.conversations = (uint32_t)strtoul(v, NULL, 10);
        } else if ((v = value_of(line, "passed_out", ':')) != NULL) {
            s.passed_out = strtoull(v, NULL, 10);
        } else if ((v = value_of(line, "passed_in", ':')) != NULL) {
            s.passed_in = strtoull(v, NULL, 10);
        }
    }
    return s;
}

struct firewallconf firewallconf_default(void) {
    return (struct firewallconf){.ping = true, .rule = {{.lo = 22, .hi = 22}}, .rules = 1};
}

bool fwrule_typed(const char *text, struct fwrule *rule) {
    char *end = NULL;
    unsigned long lo, hi;
    while (*text == ' ') {
        text++;
    }
    if (*text < '0' || *text > '9') {
        return false;
    }
    lo = hi = strtoul(text, &end, 10);
    if (*end == '-' && end[1] >= '0' && end[1] <= '9') {
        hi = strtoul(end + 1, &end, 10);
    }
    while (*end == ' ') {
        end++;
    }
    if (*end != '\0' || lo == 0 || hi < lo || hi > 65535u) {
        return false;
    }
    rule->lo = (uint16_t)lo, rule->hi = (uint16_t)hi;
    return true;
}

/* "tcp 22" or "udp 5000-5010" */
static bool read_rule(const char *v, struct fwrule *rule) {
    if (strncmp(v, "tcp ", 4) != 0 && strncmp(v, "udp ", 4) != 0) {
        return false;
    }
    rule->udp = v[0] == 'u';
    return fwrule_typed(v + 4, rule);
}

bool firewallconf_add(struct firewallconf *c, const struct fwrule *rule) {
    for (uint32_t i = 0; i < c->rules; i++) {
        if (c->rule[i].udp == rule->udp && c->rule[i].lo == rule->lo && c->rule[i].hi == rule->hi) {
            return true; /* there already */
        }
    }
    if (c->rules == POLICY_RULES) {
        return false;
    }
    c->rule[c->rules++] = *rule;
    return true;
}

void firewallconf_remove(struct firewallconf *c, uint32_t at) {
    if (at >= c->rules) {
        return;
    }
    memmove(&c->rule[at], &c->rule[at + 1], (c->rules - at - 1) * sizeof c->rule[0]);
    c->rules--;
}

struct firewallconf firewallconf_parse(const char *text, size_t n) {
    struct firewallconf c = {.ping = true};
    struct fwrule rule;
    char line[POLICY_LINE];
    const char *v;
    bool any = false;
    for (size_t at = 0; next_line(text, n, &at, line, sizeof line);) {
        if ((v = value_of(line, "firewall", '=')) != NULL) {
            c.on = strcmp(v, "on") == 0, any = true;
        } else if ((v = value_of(line, "ping", '=')) != NULL) {
            c.ping = strcmp(v, "off") != 0;
        } else if ((v = value_of(line, "allow", '=')) != NULL && read_rule(v, &rule)) {
            (void)firewallconf_add(&c, &rule);
        }
    }
    return any ? c : firewallconf_default();
}

size_t firewallconf_format(const struct firewallconf *c, char *out) {
    size_t at = (size_t)snprintf(out, POLICY_BYTES, "firewall=%s\nping=%s\n", c->on ? "on" : "off", c->ping ? "on" : "off");
    for (uint32_t i = 0; i < c->rules; i++) {
        const struct fwrule *r = &c->rule[i];
        at += (size_t)snprintf(out + at, POLICY_BYTES - at, "allow=%s %u", r->udp ? "udp" : "tcp", r->lo);
        at += (size_t)snprintf(out + at, POLICY_BYTES - at, r->hi != r->lo ? "-%u\n" : "\n", r->hi);
    }
    return at;
}

/* What a well-known port is for, or "". */
static const char *port_note(const struct fwrule *r) {
    static const struct {
        uint16_t port;
        const char *note;
    } known[] = {{22, "SSH"}, {53, "DNS"}, {80, "Web"}, {443, "Web, secure"}, {5900, "Screen sharing (VNC)"}};
    for (size_t i = 0; r->lo == r->hi && i < sizeof known / sizeof known[0]; i++) {
        if (known[i].port == r->lo) {
            return known[i].note;
        }
    }
    return "";
}

void fwrule_line(const struct fwrule *rule, char *out, size_t room) {
    const char *note = port_note(rule);
    int at = snprintf(out, room, "%s %u", rule->udp ? "UDP" : "TCP", rule->lo);
    if (rule->hi != rule->lo && at > 0 && (size_t)at < room) {
        at += snprintf(out + at, room - (size_t)at, "-%u", rule->hi);
    }
    if (note[0] != '\0' && at > 0 && (size_t)at < room) {
        snprintf(out + at, room - (size_t)at, "  (%s)", note);
    }
}

uint64_t firewall_refused(const char *text) {
    char line[POLICY_LINE];
    const char *v;
    for (size_t at = 0, n = strlen(text); next_line(text, n, &at, line, sizeof line);) {
        if ((v = value_of(line, "refused", ':')) != NULL) {
            return strtoull(v, NULL, 10);
        }
    }
    return 0;
}
