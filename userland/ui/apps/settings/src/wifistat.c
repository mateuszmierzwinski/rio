#include "wifistat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool wifi_name_ok(const char *name) {
    size_t n = strlen(name);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20u || c == 0x7fu) {
            return false;
        }
    }
    return n >= 1u && n < WIFI_NAME;
}

/* The next line of text[0..n) from *at on, copied into line (room given)
 * without its end; false at the text's end. A line too long for the room
 * comes back empty: it is passed over whole. */
static bool next_line(const char *text, size_t n, size_t *at, char *line, size_t room) {
    size_t from = *at, len = 0;
    if (from >= n) {
        return false;
    }
    while (from + len < n && text[from + len] != '\n') {
        len++;
    }
    *at = from + len + 1u;
    if (len > 0 && text[from + len - 1u] == '\r') {
        len--;
    }
    len = len < room ? len : 0;
    memcpy(line, text + from, len);
    line[len] = '\0';
    return true;
}

/* The value of a "key=value" line when its key is `key`, else NULL. */
static const char *value_of(const char *line, const char *key) {
    size_t k = strlen(key);
    return strncmp(line, key, k) == 0 && line[k] == '=' ? line + k + 1u : NULL;
}

/* A whole decimal number, a sign allowed, of five digits at most. */
static bool number(const char *text, int32_t *out) {
    char *end = NULL;
    long v = strtol(text, &end, 10);
    if (end == text || *end != '\0' || strlen(text) > 6u) {
        return false;
    }
    *out = (int32_t)v;
    return true;
}

/* The next word of *rest (up to a space), cut out of it; "" at its end. */
static char *word(char **rest) {
    char *w = *rest, *space = strchr(w, ' ');
    if (space != NULL) {
        *space = '\0';
        *rest = space + 1;
    } else {
        *rest = w + strlen(w);
    }
    return w;
}

/* A "net=" line's value: signal, channel, security, known, then the name. */
static void take_net(char *value, struct wifistat *out) {
    struct wifi_net net = {0};
    char *rest = value;
    const char *signal = word(&rest), *channel = word(&rest), *security = word(&rest), *known = word(&rest);
    if (out->count >= WIFI_NETS || !number(signal, &net.signal) || !number(channel, &net.channel) || !wifi_name_ok(rest)) {
        return;
    }
    net.wpa2 = strcmp(security, "WPA2") == 0;
    net.known = strcmp(known, "1") == 0;
    snprintf(net.name, sizeof net.name, "%s", rest);
    out->net[out->count++] = net;
}

static void take_status_line(char *line, struct wifistat *out) {
    const char *v;
    if ((v = value_of(line, "adapter")) != NULL) {
        out->adapter = strcmp(v, "yes") == 0;
    } else if ((v = value_of(line, "wifi")) != NULL) {
        out->off = strcmp(v, "off") == 0;
    } else if ((v = value_of(line, "state")) != NULL && strlen(v) < WIFI_WORD) {
        snprintf(out->state, sizeof out->state, "%s", v);
    } else if ((v = value_of(line, "network")) != NULL && wifi_name_ok(v)) {
        snprintf(out->network, sizeof out->network, "%s", v);
    } else if ((v = value_of(line, "channel")) != NULL) {
        (void)number(v, &out->channel);
    } else if ((v = value_of(line, "signal")) != NULL) {
        (void)number(v, &out->signal);
    } else if ((v = value_of(line, "stations")) != NULL) {
        (void)number(v, &out->stations);
    } else if ((v = value_of(line, "address")) != NULL && strlen(v) < WIFI_WORD) {
        snprintf(out->address, sizeof out->address, "%s", v);
    } else if (value_of(line, "net") != NULL) {
        take_net(line + 4, out);
    }
}

bool wifistat_parse(const char *text, size_t n, struct wifistat *out) {
    char line[128];
    size_t at = 0;
    *out = (struct wifistat){0};
    while (text != NULL && next_line(text, n, &at, line, sizeof line)) {
        take_status_line(line, out);
    }
    return out->adapter;
}

static const char *band_of(int32_t channel) {
    return channel > 14 ? "5 GHz" : "2.4 GHz";
}

/* How well a signal of so many dBm is heard, in a word. */
static const char *heard_as(int32_t dbm) {
    if (dbm >= -60) {
        return "strong";
    }
    return dbm >= -75 ? "good" : "weak";
}

static const struct {
    const char *state, *before, *after; /* the network's name stands between them; before NULL: it is not said */
} states[] = {
    {"off", NULL, "Wi-Fi is off."},
    {"idle", NULL, "Not joined to a network."},
    {"joining", "Joining ", "..."},
    {"no-key", "No password is kept for ", ". Choose it below and type its password."},
    {"wrong-password", "", " did not accept the password. Type it again."},
    {"not-heard", "", " is not heard here. Trying again."},
    {"not-wpa2", "", " is not guarded by WPA2 with a password: it cannot be joined yet."},
    {"refused", "", " refused this computer. Trying again."},
    {"hotspot-no-key", NULL, "The hotspot has no name or no password yet: give both below."},
};

void wifistat_says(const struct wifistat *s, char out[WIFI_LINE]) {
    const char *name = s->network[0] != '\0' ? s->network : "The network";
    if (strcmp(s->state, "stopped") == 0) {
        snprintf(out, WIFI_LINE, "The Wi-Fi service is not running.");
        return;
    }
    if (!s->adapter) {
        snprintf(out, WIFI_LINE, "USB Wi-Fi card is not detected.");
        return;
    }
    if (strcmp(s->state, "hotspot") == 0) {
        snprintf(out, WIFI_LINE, "Hotspot %s is on: channel %d, %d joined", name, (int)s->channel, (int)s->stations);
        return;
    }
    if (strcmp(s->state, "joined") == 0) {
        snprintf(out, WIFI_LINE, "Joined to %s: channel %d (%s), %d dBm", name, (int)s->channel, band_of(s->channel), (int)s->signal);
        return;
    }
    for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
        if (strcmp(s->state, states[i].state) == 0) {
            snprintf(out, WIFI_LINE, "%s%s%s", states[i].before != NULL ? states[i].before : "", states[i].before != NULL ? name : "",
                     states[i].after);
            return;
        }
    }
    snprintf(out, WIFI_LINE, "The link is down. Trying again.");
}

void wifistat_net_line(const struct wifistat *s, const struct wifi_net *net, char *out, size_t room) {
    const char *mark = "";
    if (!net->wpa2) {
        mark = ", cannot be joined (not WPA2)";
    } else if (strcmp(s->state, "joined") == 0 && strcmp(s->network, net->name) == 0) {
        mark = ", joined";
    } else if (net->known) {
        mark = ", saved";
    }
    snprintf(out, room, "%s  (%s, %s%s)", net->name, heard_as(net->signal), band_of(net->channel), mark);
}

/* One of the hotspot's three lines taken, when the line is one. */
static void take_hotspot_line(const char *line, struct wificonf *c) {
    const char *v;
    int32_t channel = 0;
    if ((v = value_of(line, "hotspot")) != NULL) {
        c->hotspot = strcmp(v, "on") == 0;
    } else if ((v = value_of(line, "hotspot_name")) != NULL && wifi_name_ok(v)) {
        snprintf(c->hotspot_name, sizeof c->hotspot_name, "%s", v);
    } else if ((v = value_of(line, "hotspot_guard")) != NULL) {
        c->hotspot_portal = strcmp(v, "portal") == 0;
    } else if ((v = value_of(line, "hotspot_channel")) != NULL && number(v, &channel) && channel >= 1 && channel <= 13) {
        c->hotspot_channel = channel;
    }
}

static void take_conf_line(const char *line, struct wificonf *c) {
    const char *v;
    int32_t revision = 0;
    if ((v = value_of(line, "network")) != NULL && wifi_name_ok(v)) {
        snprintf(c->network, sizeof c->network, "%s", v);
    } else if ((v = value_of(line, "address")) != NULL) {
        c->keep = strcmp(v, "keep") == 0;
    } else if ((v = value_of(line, "band")) != NULL) {
        c->band = strcmp(v, "5") == 0 ? WIFI_BAND_5 : (strcmp(v, "2.4") == 0 ? WIFI_BAND_2G4 : WIFI_BAND_ANY);
    } else if ((v = value_of(line, "wifi")) != NULL) {
        c->off = strcmp(v, "off") == 0;
    } else if ((v = value_of(line, "revision")) != NULL && number(v, &revision) && revision >= 0) {
        c->revision = (uint32_t)revision;
    } else {
        take_hotspot_line(line, c);
    }
}

struct wificonf wificonf_parse(const char *text, size_t n) {
    struct wificonf c = {0};
    char line[128];
    size_t at = 0;
    while (text != NULL && next_line(text, n, &at, line, sizeof line)) {
        take_conf_line(line, &c);
    }
    return c;
}

size_t wificonf_format(const struct wificonf *c, char *out) {
    static const char *const band[] = {"", "band=5\n", "band=2.4\n"};
    int n;
    if (c->network[0] != '\0' && !wifi_name_ok(c->network)) {
        return 0;
    }
    if (c->hotspot_name[0] != '\0' && !wifi_name_ok(c->hotspot_name)) {
        return 0;
    }
    n = snprintf(out, WIFI_CONF_BYTES, "wifi=%s\nnetwork=%s\naddress=%s\n%srevision=%u\nhotspot=%s\nhotspot_name=%s\nhotspot_channel=%d\nhotspot_guard=%s\n",
                 c->off ? "off" : "on", c->network, c->keep ? "keep" : "dhcp", band[c->band <= WIFI_BAND_2G4 ? c->band : WIFI_BAND_ANY],
                 (unsigned)(c->revision % 100000u), c->hotspot ? "on" : "off", c->hotspot_name,
                 (int)(c->hotspot_channel >= 1 && c->hotspot_channel <= 13 ? c->hotspot_channel : 0), c->hotspot_portal ? "portal" : "wpa2");
    return n > 0 && (size_t)n < WIFI_CONF_BYTES ? (size_t)n : 0;
}
