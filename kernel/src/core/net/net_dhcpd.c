/* net_dhcpd — see net_dhcpd.h. Every option is read within its own length
 * and the datagram's; a request is believed only for the address this
 * giver holds for that hardware address. */
#include "core/net/net_dhcpd.h"

#include "core/net/net_internal.h"

#define BOOTP_FIXED    236u
#define DHCP_MAGIC     0x63825363u
#define REPLY_LEN      300u
#define BOOTREQUEST    1u
#define BOOTREPLY      2u
#define OPT_MASK       1u
#define OPT_ROUTER     3u
#define OPT_DNS        6u
#define OPT_WELCOME_PAGE 114u /* RFC 8910: where a captive portal's page is */
#define OPT_REQUESTED  50u
#define OPT_LEASE      51u
#define OPT_MSG_TYPE   53u
#define OPT_SERVER_ID  54u
#define OPT_END        255u
#define MSG_DISCOVER   1u
#define MSG_OFFER      2u
#define MSG_REQUEST    3u
#define MSG_ACK        5u
#define MSG_NAK        6u
#define MSG_RELEASE    7u
#define OFFER_HELD_MS  30000u

/* What a client's message says that the giver uses. */
struct asked {
    uint8_t type;
    ip4_t wanted, server;
    const uint8_t *mac;
};

static void read_option(struct asked *a, uint8_t code, const uint8_t *v, uint32_t len) {
    if (code == OPT_MSG_TYPE && len == 1u) {
        a->type = v[0];
    } else if (code == OPT_REQUESTED && len == 4u) {
        a->wanted = get32(v);
    } else if (code == OPT_SERVER_ID && len == 4u) {
        a->server = get32(v);
    }
}

/* False for anything that is not a client's well-formed DHCP message. */
static bool read_message(const struct udp_datagram *d, struct asked *a) {
    const uint8_t *m = d->data;
    uint32_t at = BOOTP_FIXED + 4u;
    if (d->len < at || m[0] != BOOTREQUEST || m[1] != 1u || m[2] != ETH_ALEN || get32(m + BOOTP_FIXED) != DHCP_MAGIC) {
        return false;
    }
    *a = (struct asked){.mac = m + 28, .wanted = get32(m + 12)};
    while (at < d->len && m[at] != OPT_END) {
        if (m[at] == 0) {
            at++;
            continue;
        }
        if (at + 2u > d->len || at + 2u + m[at + 1] > d->len) {
            return false;
        }
        read_option(a, m[at], m + at + 2, m[at + 1]);
        at += 2u + m[at + 1];
    }
    return a->type != 0;
}

static bool is_held(const struct dhcpd_lease *l, uint64_t now_ms) {
    return l->until_ms != 0 && l->until_ms > now_ms;
}

uint32_t net_dhcpd_leases(const struct net_dhcpd *g, uint64_t now_ms) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < DHCPD_LEASES; i++) {
        n += is_held(&g->lease[i], now_ms) ? 1u : 0u;
    }
    return n;
}

static int lease_of(const struct net_dhcpd *g, const uint8_t *mac, uint64_t now_ms) {
    for (uint32_t i = 0; i < DHCPD_LEASES; i++) {
        if (is_held(&g->lease[i], now_ms) && mac_equal(g->lease[i].mac, mac)) {
            return (int)i;
        }
    }
    return -1;
}

/* The lease this hardware address has, or a free one held for it for the
 * time an offer takes; -1 when all are out. */
static int lease_for(struct net_dhcpd *g, const uint8_t *mac, uint64_t now_ms) {
    int slot = lease_of(g, mac, now_ms);
    for (uint32_t i = 0; i < DHCPD_LEASES && slot < 0; i++) {
        if (!is_held(&g->lease[i], now_ms)) {
            slot = (int)i;
            net_copy(g->lease[i].mac, mac, ETH_ALEN);
            g->lease[i].until_ms = now_ms + OFFER_HELD_MS;
        }
    }
    return slot;
}

static uint32_t put_ip(uint8_t *m, uint32_t at, uint8_t code, ip4_t ip) {
    m[at] = code;
    m[at + 1] = 4;
    put32(m + at + 2, ip);
    return at + 6u;
}

/* A number of 0 to 255 in decimal at m[at]; where the next byte goes. */
static uint32_t put_decimal(uint8_t *m, uint32_t at, uint32_t n) {
    if (n >= 100u) {
        m[at++] = (uint8_t)('0' + n / 100u);
    }
    if (n >= 10u) {
        m[at++] = (uint8_t)('0' + n / 10u % 10u);
    }
    m[at++] = (uint8_t)('0' + n % 10u);
    return at;
}

/* Where a welcome page is (RFC 8910): "http://<this interface's address>/", for a computer that shows such a
 * page by itself when it joins. */
static uint32_t put_welcome_page(uint8_t *m, uint32_t at, ip4_t ip) {
    static const char scheme[] = "http://";
    uint32_t text = at + 2u;
    net_copy(m + text, scheme, sizeof scheme - 1u);
    text += sizeof scheme - 1u;
    for (int32_t shift = 24; shift >= 0; shift -= 8) {
        text = put_decimal(m, text, (ip >> shift) & 255u);
        m[text++] = shift != 0 ? '.' : '/';
    }
    m[at] = OPT_WELCOME_PAGE;
    m[at + 1] = (uint8_t)(text - at - 2u);
    return text;
}

/* The answer to `request` (the client's own bytes): `type`, and `yours`
 * with what goes with an address unless it is a refusal. To everybody on
 * the interface: the client has no address to be reached at yet. */
static void answer(struct netif *nif, const uint8_t *request, uint8_t type, ip4_t yours) {
    const struct net_dhcpd *g = nif->dhcpd;
    uint8_t m[REPLY_LEN];
    uint32_t at = BOOTP_FIXED + 4u;
    net_zero(m, sizeof m);
    m[0] = BOOTREPLY, m[1] = 1, m[2] = ETH_ALEN;
    net_copy(m + 4, request + 4, 4);   /* the transaction */
    net_copy(m + 10, request + 10, 2); /* its flags */
    net_copy(m + 28, request + 28, 16);
    put32(m + 16, yours);
    put32(m + 20, nif->ip);
    put32(m + BOOTP_FIXED, DHCP_MAGIC);
    m[at] = OPT_MSG_TYPE, m[at + 1] = 1, m[at + 2] = type;
    at = put_ip(m, at + 3u, OPT_SERVER_ID, nif->ip);
    if (type != MSG_NAK) {
        at = put_ip(m, at, OPT_LEASE, g->lease_s);
        at = put_ip(m, at, OPT_MASK, nif->mask);
        at = put_ip(m, at, OPT_ROUTER, nif->ip);
        at = g->dns != 0 ? put_ip(m, at, OPT_DNS, g->dns) : at;
        at = nif->gated ? put_welcome_page(m, at, nif->ip) : at;
    }
    m[at] = OPT_END;
    (void)net_udp_send_from(nif, nif->ip, IP4_BROADCAST, DHCP_SERVER_PORT, DHCP_CLIENT_PORT, m, sizeof m);
}

static void on_discover(struct netif *nif, const struct udp_datagram *d, const struct asked *a) {
    int slot = lease_for(nif->dhcpd, a->mac, nif->now_ms);
    if (slot >= 0) {
        answer(nif, d->data, MSG_OFFER, nif->dhcpd->first + (uint32_t)slot);
    }
}

/* A request is granted for the address held for its sender and refused
 * for any other; one that names another server is that server's. */
static void on_request(struct netif *nif, const struct udp_datagram *d, const struct asked *a) {
    struct net_dhcpd *g = nif->dhcpd;
    int slot = lease_of(g, a->mac, nif->now_ms);
    if (a->server != 0 && a->server != nif->ip) {
        if (slot >= 0) {
            g->lease[slot].until_ms = 0;
        }
        return;
    }
    if (slot < 0 || g->first + (uint32_t)slot != a->wanted) {
        answer(nif, d->data, MSG_NAK, 0);
        return;
    }
    g->lease[slot].until_ms = nif->now_ms + (uint64_t)g->lease_s * 1000u;
    g->given++;
    answer(nif, d->data, MSG_ACK, a->wanted);
}

void net_dhcpd_input(struct netif *nif, const struct udp_datagram *d) {
    struct asked a;
    int slot;
    if (nif->ip == 0 || !read_message(d, &a)) {
        return;
    }
    if (a.type == MSG_DISCOVER) {
        on_discover(nif, d, &a);
    } else if (a.type == MSG_REQUEST) {
        on_request(nif, d, &a);
    } else if (a.type == MSG_RELEASE && (slot = lease_of(nif->dhcpd, a.mac, nif->now_ms)) >= 0) {
        nif->dhcpd->lease[slot].until_ms = 0;
    }
}
