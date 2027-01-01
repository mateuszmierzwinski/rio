#include "arch/riscv/trap.h"
#include "kernel/net.h"

#include "core/console.h"
#include "core/net/net_dhcpd.h"
#include "core/net/net_filter.h"
#include "core/net/net_internal.h"
#include "core/net/net_share.h"
#include "core/net/tcp.h"
#include "core/errno.h"
#include "drivers/virtio_net.h"
#include "kernel/klock.h"
#include "kernel/random.h"
#include "arch/riscv/timer.h"

#define NET_TICK_NS   10000000ull  /* the stack's tick: 10 ms */
#define PING_COUNT    3u
#define PING_ID       0x6d6bu      /* "mk" */
#define PING_EVERY_MS 200u

/* The interface plus what the boot-time ping is doing. */
struct knet {
    struct netif nif;
    /* The second wired port (plan K11.1): an interface of its own beside the
     * first, under the same sockets. Attached or not, by `second_attached`. */
    struct netif second;
    bool second_attached;
    uint8_t second_mac[ETH_ALEN];
    struct netdev_port second_dev;
    /* The Wi-Fi adapter's network (plan K11.3): a third interface, "wlan0",
     * there once the adapter first joined a network; `wifi_up` while it is
     * in one, `wifi_keeps` when it may hold the computer's set address. */
    struct netif wifi;
    bool wifi_attached, wifi_up, wifi_keeps;
    bool wifi_serves; /* the adapter is an access point: wlan0 may be an output of sharing (plan K11.6) */
    uint8_t wifi_mac[ETH_ALEN];
    struct netdev_port wifi_dev;
    struct tcp_stack tcp;
    uint64_t last_tick_ns;
    uint32_t pings_sent;
    uint32_t pings_answered;
    ip4_t pinged;
    uint32_t net_ticks;
    uint64_t next_ping_ms;
};

static struct knet knet;

/* **Which interface is preferred** (plan K11.3; Matt, 2026-12-31): a wire
 * before Wi-Fi, and of two wires the one plugged in last. The stack takes
 * the lower number between interfaces that reach a place equally well. */
enum { METRIC_WIRE_NEWEST = 100, METRIC_WIRE_OLDER = 101, METRIC_WIFI = 600 };

/* The first wired card as it was given, and **the computer's set address**
 * (the boot options', a manual one): it is the first port's while that has
 * a cable, and the Wi-Fi network's when the wire is out and the adapter
 * was told to keep it, so the computer answers at one address whichever of
 * the two carries it. */
static struct {
    uint8_t mac[ETH_ALEN];
    struct netdev_port dev;
    bool fixed;
    ip4_t ip, mask, gateway, dns;
} wired;

static void on_frame(void *self, const uint8_t *frame, uint32_t len) {
    (void)self;
    net_input(&knet.nif, frame, len);
}

/* A resolver the command line named, which outlives any lease: a lease
 * that arrives later would otherwise overwrite it, and the override is
 * there precisely because the lease's resolver is not wanted. */
static ip4_t dns_override;

static void tell_the_givers_the_resolver(void);

static void on_bound(void *self, const struct netif *nif) {
    char ip[16], gw[16], dns[16];
    uint32_t prefix = 0;
    (void)self;
    for (uint32_t m = nif->mask; m & 0x80000000u; m <<= 1) {
        prefix++;
    }
    /* Where the address came from, because "dhcp, lease 0 s" for an address
     * nobody leased is a line that makes a reader doubt the rest. */
    if (nif->dhcp.state == DHCP_OFF) {
        kprintf("net: %s %s/%u gw %s dns %s (configured, no dhcp)\n", nif->name, ip4_format(nif->ip, ip), prefix,
                ip4_format(nif->gateway, gw), ip4_format(nif->dns, dns));
    } else {
        kprintf("net: %s %s/%u gw %s dns %s (dhcp, lease %u s)\n", nif->name, ip4_format(nif->ip, ip), prefix,
                ip4_format(nif->gateway, gw), ip4_format(nif->dns, dns), nif->lease_s);
    }
    {
        char ip6[40];
        (void)ip6_format(nif->ip6_link_local, ip6);
        kprintf("net: %s %s/64 (IPv6 link-local)\n", nif->name, ip6);
    }
    tell_the_givers_the_resolver();
    if (dns_override != 0 && nif->dns != dns_override) {
        ((struct netif *)(uintptr_t)nif)->dns = dns_override;
        kprintf("net: keeping the resolver the command line named (%s)\n",
                ip4_format(dns_override, dns));
    }
}

/* Counted, and said in `knet_report`: the boot's three pings land in the
 * first program's opening moments, and a line from here is console time
 * with the kernel lock held (and the program's queued output sent first). */
static void on_echo_reply(void *self, ip4_t from, uint16_t seq) {
    (void)self;
    (void)seq;
    knet.pings_answered++;
    knet.pinged = from;
}

/* After DHCP: a few pings of the gateway, PING_EVERY_MS apart. */
static void maybe_ping(struct knet *k) {
    if (k->nif.ip == 0 || k->nif.gateway == 0 || k->pings_sent >= PING_COUNT || k->nif.now_ms < k->next_ping_ms) {
        return;
    }
    k->pings_sent++;
    (void)net_ping(&k->nif, k->nif.gateway, PING_ID, (uint16_t)k->pings_sent);
    k->next_ping_ms = k->nif.now_ms + PING_EVERY_MS;
}

static void on_tick(void *self, uint64_t now_ns) {
    struct knet *k = self;
    if (now_ns - k->last_tick_ns < NET_TICK_NS) {
        return;
    }
    k->last_tick_ns = now_ns;
    k->net_ticks++;
    for (struct netif *l = &k->nif; l != NULL; l = l->link_next) {
        net_tick(l, now_ns / 1000000u);
    }
    tcp_tick(&k->tcp, now_ns / 1000000u);
    maybe_ping(k);
}

static bool stack_is_up;

struct frame_sink knet_init(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    static const struct net_events events = {.dhcp_bound = on_bound, .echo_reply = on_echo_reply};
    struct udp_handler echo = net_echo_service();
    uint32_t seed;
    stack_is_up = true;
    net_init(&knet.nif, mac, dev, &events);
    random_fill(&seed, sizeof seed);
    (void)tcp_init(&knet.tcp, &knet.nif, seed);
    (void)net_udp_bind(&knet.nif, NET_ECHO_PORT, &echo);
    net_share_attach(&knet.nif, knet_share_state());
    net_filter_attach(&knet.nif, knet_filter());
    for (uint32_t i = 0; i < ETH_ALEN; i++) {
        wired.mac[i] = mac[i];
    }
    wired.dev = *dev;
    knet.nif.metric = METRIC_WIRE_NEWEST;
    return (struct frame_sink){.frame = on_frame, .self = NULL};
}

/* `nif` on its device with nothing known of any network, as at its start. */
static void forget_the_network(struct netif *nif, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    net_rebind(nif, mac, dev);
    nif->now_ms = timer_ns() / 1000000u;
}

static void ask_for_an_address(struct netif *nif) {
    uint32_t xid = 0;
    random_fill(&xid, sizeof xid);
    nif->now_ms = timer_ns() / 1000000u;
    dhcp_start(nif, xid);
}

/* The set address in force on `nif`, and said to the neighbours: they may
 * still hold another device's hardware address for it. */
static void give_the_set_address(struct netif *nif) {
    nif->ip = wired.ip, nif->mask = wired.mask, nif->gateway = wired.gateway, nif->dns = wired.dns;
    (void)arp_request(nif, nif->ip);
    if (nif->gateway != 0) {
        (void)arp_request(nif, nif->gateway);
    }
    kprintf("net: %s holds the set address now\n", nif->name);
}

/* An address set on the first port (not leased) is the one to keep. */
static void remember_the_set_address(void) {
    if (knet.nif.dhcp.state != DHCP_OFF || knet.nif.ip == 0) {
        return;
    }
    wired.fixed = true;
    wired.ip = knet.nif.ip, wired.mask = knet.nif.mask, wired.gateway = knet.nif.gateway, wired.dns = knet.nif.dns;
}

static bool wifi_is_to_hold_it(void) {
    return knet.wifi_up && knet.wifi_keeps && !knet.wifi.shares && (knet.nif.no_carrier || knet.nif.shares);
}

/* The set address moved to where it belongs now, when that changed: to the
 * Wi-Fi network (the first port then holds none), or back to the first
 * port (the Wi-Fi network is then asked for one of its own). */
static void settle_the_set_address(void) {
    if (!wired.fixed) {
        return;
    }
    if (wifi_is_to_hold_it() && knet.wifi.ip != wired.ip) {
        forget_the_network(&knet.nif, wired.mac, &wired.dev);
        forget_the_network(&knet.wifi, knet.wifi_mac, &knet.wifi_dev);
        give_the_set_address(&knet.wifi);
    } else if (!wifi_is_to_hold_it() && !knet.nif.shares && knet.nif.ip != wired.ip) {
        if (knet.wifi_up) {
            forget_the_network(&knet.wifi, knet.wifi_mac, &knet.wifi_dev);
            ask_for_an_address(&knet.wifi);
        }
        give_the_set_address(&knet.nif);
    }
}

static void on_wifi_frame(void *self, const uint8_t *frame, uint32_t len) {
    (void)self;
    net_input(&knet.wifi, frame, len);
}

struct frame_sink knet_carry_over(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev, bool keep_address) {
    remember_the_set_address();
    for (uint32_t i = 0; i < ETH_ALEN; i++) {
        knet.wifi_mac[i] = mac[i];
    }
    knet.wifi_dev = *dev;
    if (!knet.wifi_attached) {
        net_attach(&knet.nif, &knet.wifi, "wlan0", mac, dev);
        knet.wifi_attached = true;
    }
    forget_the_network(&knet.wifi, mac, dev);
    knet.wifi.metric = METRIC_WIFI;
    knet.wifi.no_carrier = false;
    knet.wifi_up = true;
    knet.wifi_serves = false;
    knet.wifi_keeps = keep_address;
    if (wired.fixed && wifi_is_to_hold_it()) {
        settle_the_set_address();
    } else {
        ask_for_an_address(&knet.wifi);
    }
    kprintf("net: wlan0 is in a network (%02x:%02x:%02x:.., %s)\n", mac[0], mac[1], mac[2],
            knet.wifi.ip != 0 ? "the set address" : "asking by DHCP");
    return (struct frame_sink){.frame = on_wifi_frame, .self = NULL};
}

struct frame_sink knet_serve_over(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    for (uint32_t i = 0; i < ETH_ALEN; i++) {
        knet.wifi_mac[i] = mac[i];
    }
    knet.wifi_dev = *dev;
    if (!knet.wifi_attached) {
        net_attach(&knet.nif, &knet.wifi, "wlan0", mac, dev);
        knet.wifi_attached = true;
    }
    if (!knet.wifi.shares) {
        forget_the_network(&knet.wifi, mac, dev);
    }
    knet.wifi.metric = METRIC_WIFI;
    knet.wifi.no_carrier = false;
    knet.wifi_up = true;
    knet.wifi_keeps = false;
    knet.wifi_serves = true;
    settle_the_set_address();
    kprintf("net: wlan0 is an access point (%02x:%02x:%02x:..)\n", mac[0], mac[1], mac[2]);
    return (struct frame_sink){.frame = on_wifi_frame, .self = NULL};
}

void knet_carry_back(void) {
    if (!knet.wifi_up || !stack_is_up) {
        return;
    }
    knet.wifi_up = false;
    knet.wifi_serves = false;
    forget_the_network(&knet.wifi, knet.wifi_mac, &knet.wifi_dev);
    knet.wifi.no_carrier = true;
    settle_the_set_address();
    kprintf("net: wlan0 left its network\n");
}

/* The port a cable just came into is the preferred wire. */
static void prefer_the_wire_of(struct netif *nif) {
    knet.nif.metric = METRIC_WIRE_OLDER;
    if (knet.second_attached) {
        knet.second.metric = METRIC_WIRE_OLDER;
    }
    nif->metric = METRIC_WIRE_NEWEST;
}

void knet_first_cable(bool in) {
    if (!stack_is_up || knet.nif.no_carrier == !in) {
        return;
    }
    remember_the_set_address();
    knet.nif.no_carrier = !in;
    if (knet.nif.shares) {
        return; /* its address is the one it gives its computers from */
    }
    if (in) {
        prefer_the_wire_of(&knet.nif);
    }
    if (wired.fixed) {
        settle_the_set_address();
        return;
    }
    forget_the_network(&knet.nif, wired.mac, &wired.dev);
    if (in) {
        ask_for_an_address(&knet.nif);
    }
}

/* ── Internet connection sharing and the firewall (plan K11.4, K11.5) ── */

#define INSIDE_NET(n)   IP4(10, 42, (n), 0)
#define INSIDE_MASK     IP4(255, 255, 255, 0)
#define INSIDE_FIRST    10u   /* the first address given out, in the interface's network */
#define INSIDE_LEASE_S  3600u
#define KNET_LINKS      3u

static int send_nowhere(void *self, const uint8_t *frame, uint32_t len);

static struct net_share share;
static struct net_filter filter;
static struct net_dhcpd givers[KNET_LINKS];

struct net_share *knet_share_state(void) {
    return &share;
}

struct net_filter *knet_filter(void) {
    return &filter;
}

/* Where `link` stands among the stack's interfaces, from 0. */
static uint32_t place_of(const struct netif *link) {
    uint32_t n = 0;
    for (const struct netif *l = &knet.nif; l != NULL && l != link; l = l->link_next) {
        n++;
    }
    return n;
}

/* Each address giver hands out the resolver of the network; a gated interface's hands out the interface's own
 * address, where the welcome page's name service answers (plan E4.35). */
static void tell_the_givers_the_resolver(void) {
    ip4_t dns = knet_resolver();
    for (uint32_t i = 0; i < KNET_LINKS; i++) {
        givers[i].dns = dns;
    }
    for (struct netif *l = &knet.nif; l != NULL; l = l->link_next) {
        if (l->shares && l->gated) {
            givers[place_of(l)].dns = l->ip;
        }
    }
}

static void forget_all_of(struct netif *l) {
    uint8_t mac[ETH_ALEN];
    struct netdev_port dev = l->dev;
    net_copy(mac, l->mac, ETH_ALEN);
    forget_the_network(l, mac, &dev);
}

/* A port that holds a leased address is plugged into a network that gives
 * addresses already: giving them there too would hand that network's
 * computers a gateway that is not theirs. */
static bool gets_its_address_from_a_network(const struct netif *l) {
    return !l->shares && l->ip != 0 && l->dhcp.state != DHCP_OFF;
}

/* `l` becomes a shared interface: a network of its own, this host its
 * gateway and its address giver. */
static void share_on(struct netif *l) {
    uint32_t n = place_of(l);
    forget_all_of(l);
    l->shares = true;
    l->ip = INSIDE_NET(n + 1u) | 1u, l->mask = INSIDE_MASK;
    givers[n] = (struct net_dhcpd){.on = true, .first = INSIDE_NET(n + 1u) | INSIDE_FIRST, .lease_s = INSIDE_LEASE_S};
    l->dhcpd = &givers[n];
}

/* `l` is an ordinary interface again and looks for its network as one
 * whose cable has just come in. */
static void share_off(struct netif *l) {
    l->shares = false;
    l->gated = false;
    l->dhcpd = NULL;
    forget_all_of(l);
    if (l == &knet.nif) {
        remember_the_set_address();
        if (wired.fixed) {
            settle_the_set_address();
            return;
        }
    }
    if (!l->no_carrier && l != &knet.wifi) {
        ask_for_an_address(l);
    }
}

void knet_share_stop(void) {
    share.on = false;
    share.uplink = NULL;
    net_zero(share.flow, sizeof share.flow);
    for (struct netif *l = &knet.nif; l != NULL; l = l->link_next) {
        if (l->shares) {
            share_off(l);
        }
    }
}

int knet_share_start(struct netif *uplink, struct netif *const outputs[], uint32_t n) {
    if (!stack_is_up || uplink == NULL || n == 0) {
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (outputs[i] == NULL || outputs[i] == uplink) {
            return KERR_INVAL;
        }
        if (outputs[i] == &knet.wifi && !knet.wifi_serves) {
            return KERR_NOSYS; /* only while the adapter is an access point: plan K11.6 */
        }
        if (gets_its_address_from_a_network(outputs[i])) {
            return KERR_BUSY;
        }
    }
    knet_share_stop();
    for (uint32_t i = 0; i < n; i++) {
        share_on(outputs[i]);
    }
    settle_the_set_address();
    tell_the_givers_the_resolver();
    share.uplink = uplink;
    share.on = true;
    return KERR_OK;
}

int knet_gate(struct netif *l, bool on) {
    if (l == NULL || (on && !l->shares)) {
        return KERR_INVAL;
    }
    if (l->gated != on) {
        net_share_forget_all(&share);
    }
    l->gated = on;
    tell_the_givers_the_resolver();
    return KERR_OK;
}

/* wlan0 is there to be named before the adapter has joined anything:
 * sharing may be set at boot, ahead of the Wi-Fi service. */
static void have_wlan0(void) {
    static const uint8_t no_address[ETH_ALEN];
    static const struct netdev_port no_card = {.send = send_nowhere};
    if (knet.wifi_attached || !stack_is_up) {
        return;
    }
    net_attach(&knet.nif, &knet.wifi, "wlan0", no_address, &no_card);
    knet.wifi_attached = true;
    knet.wifi.metric = METRIC_WIFI;
    knet.wifi.no_carrier = true;
}

struct netif *knet_link_named(const char *name, uint32_t len) {
    have_wlan0();
    for (struct netif *l = &knet.nif; l != NULL; l = l->link_next) {
        uint32_t i = 0;
        while (i < len && l->name[i] != '\0' && l->name[i] == name[i]) {
            i++;
        }
        if (i == len && l->name[i] == '\0') {
            return l;
        }
    }
    return NULL;
}

static void on_second_frame(void *self, const uint8_t *frame, uint32_t len) {
    (void)self;
    net_input(&knet.second, frame, len);
}

struct frame_sink knet_add_second(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    for (uint32_t i = 0; i < ETH_ALEN; i++) {
        knet.second_mac[i] = mac[i];
    }
    knet.second_dev = *dev;
    net_attach(&knet.nif, &knet.second, "eth1", mac, dev);
    knet.second_attached = true;
    knet.second.metric = METRIC_WIRE_OLDER;
    knet.second.no_carrier = true;
    return (struct frame_sink){.frame = on_second_frame, .self = NULL};
}

void knet_second_cable(bool in) {
    if (!knet.second_attached) {
        return;
    }
    knet.second.no_carrier = !in;
    if (knet.second.shares) {
        return;
    }
    /* what the port knew is of the network that was there before */
    forget_the_network(&knet.second, knet.second_mac, &knet.second_dev);
    if (in) {
        prefer_the_wire_of(&knet.second);
        ask_for_an_address(&knet.second);
    }
}

struct netif *knet_second(void) {
    return knet.second_attached ? &knet.second : NULL;
}

ip4_t knet_resolver(void) {
    const struct netif *best = NULL;
    for (const struct netif *l = &knet.nif; l != NULL; l = l->link_next) {
        if (l->dns != 0 && !l->no_carrier && (best == NULL || l->metric < best->metric)) {
            best = l;
        }
    }
    return best != NULL ? best->dns : knet.nif.dns;
}

void knet_tick(void) {
    on_tick(&knet, timer_ns());
}

static bool tickless = true;

void knet_set_tickless(bool on) {
    tickless = on;
}

/* **When the stack next needs its tick**, for the beat (`timer_add_
 * housekeeping_when`): the stack's own timers, TCP's, and the boot's pings.
 * 0 when nothing is pending — an idle network then costs no interrupts at
 * all; frames arrive by the device's interrupt. */
static uint64_t next_tick_ns(uint64_t now_ns) {
    uint64_t ms = tcp_next_deadline_ms(&knet.tcp);
    for (struct netif *l = &knet.nif; l != NULL; l = l->link_next) {
        ms = net_sooner(ms, net_next_deadline_ms(l));
    }
    if (knet.nif.ip != 0 && knet.nif.gateway != 0 && knet.pings_sent < PING_COUNT) {
        ms = net_sooner(ms, knet.next_ping_ms != 0u ? knet.next_ping_ms : now_ns / 1000000u);
    }
    return ms == 0u ? 0u : (ms * 1000000u > now_ns ? ms * 1000000u : now_ns);
}

/* On the beat: every 10 ms (`minikern.netbeat`, the control) or only when
 * the stack has something due. */
static void keep_the_stack_ticking(void) {
    if (tickless) {
        (void)timer_add_housekeeping_when(knet_tick, next_tick_ns);
    } else {
        (void)timer_add_housekeeping_hook(knet_tick);
    }
}

/* **A random first ephemeral port.** Counting from 49152 every boot gave
 * each boot's first connection the previous boot's four-tuple: a server
 * still holding that half-open connection answered the SYN with a reset,
 * and a predictable port is half of what an off-path attacker needs. */
static void seed_ephemeral_ports(void) {
    uint16_t r = 0;
    random_fill(&r, sizeof r);
    knet.nif.next_ephemeral = (uint16_t)(r % (65536u - NET_EPHEMERAL_LO));
}

void knet_start(uint32_t xid) {
    seed_ephemeral_ports();
    knet.nif.now_ms = timer_ns() / 1000000u;
    dhcp_start(&knet.nif, xid);
    keep_the_stack_ticking();
}

static int send_nowhere(void *self, const uint8_t *frame, uint32_t len) {
    (void)self;
    (void)frame;
    (void)len;
    return KERR_NETUNREACH;
}

bool knet_start_alone(void) {
    static const struct netdev_port no_card = {.send = send_nowhere};
    static const uint8_t no_address[ETH_ALEN];
    if (stack_is_up) {
        return false;
    }
    (void)knet_init(no_address, &no_card);
    knet.nif.no_carrier = true; /* no card: nothing leaves by it */
    seed_ephemeral_ports();
    knet.nif.now_ms = timer_ns() / 1000000u;
    keep_the_stack_ticking();
    return true;
}

void knet_start_static(ip4_t addr, uint32_t prefix, ip4_t gateway, ip4_t dns) {
    seed_ephemeral_ports();
    knet.nif.now_ms = timer_ns() / 1000000u;
    knet.nif.ip = addr;
    knet.nif.mask = prefix >= 32u ? 0xffffffffu : ~((1u << (32u - prefix)) - 1u);
    knet.nif.gateway = gateway;
    knet.nif.dns = dns;
    knet.nif.lease_s = 0; /* nothing granted it, so nothing expires */
    knet.nif.dhcp.state = DHCP_OFF;
    if (knet.nif.events.dhcp_bound != NULL) {
        /* The same notification as a lease: everything above only wants to
         * know that there is an address now, not where it came from. */
        knet.nif.events.dhcp_bound(knet.nif.events.self, &knet.nif);
    }
    keep_the_stack_ticking();
}

static void (*device_report)(void);

void knet_set_device_report(void (*report)(void)) {
    device_report = report;
}

void knet_report(void) {
    if (device_report != NULL) {
        device_report();
    }
    kprintf("net: %u housekeeping beats, %u net ticks, now_ms %llu, next ping %llu\n",
            timer_housekeeping_beats(), knet.net_ticks,
            (unsigned long long)knet.nif.now_ms, (unsigned long long)knet.next_ping_ms);
    {
        char ip[16];
        kprintf("net: %s answered %u of %u pings\n", ip4_format(knet.pinged, ip),
                knet.pings_answered, knet.pings_sent);
    }
    knet_report_counters();
}

void knet_report_counters(void) {
    const struct net_stats *n = &knet.nif.stats;
    const struct tcp_stats *t = &knet.tcp.stats;
    kprintf("net: IPv6 %u packets in, %u neighbour messages refused\n", n->rx_ip6, n->drop_ip6_nd);
    kprintf("net: rx %u tx %u; dropped: malformed %u checksum %u fragment %u not-ours %u arp %u "
            "rate %u no-port %u loop %u\n", n->rx_frames, n->tx_frames, n->drop_malformed, n->drop_checksum,
            n->drop_fragment, n->drop_not_ours, n->drop_arp_unsolicited, n->drop_rate_limited,
            n->drop_no_port, n->drop_loop_full);
    kprintf("tcp: in %u out %u conns %u retransmits %u resets %u; dropped: checksum %u malformed %u "
            "no-socket %u window %u order %u backlog %u reset %u\n", t->segments_in, t->segments_out,
            t->connections, t->retransmits, t->resets_sent, t->drop_checksum, t->drop_malformed,
            t->drop_no_socket, t->drop_out_of_window, t->drop_out_of_order, t->drop_backlog_full,
            t->drop_bad_reset);
    /* **Reported, because an option nobody counts is an option nobody
     * checks.** SACK is invisible when it works and invisible when it does
     * not, so the two directions are printed: blocks sent means this stack
     * told a peer what it was holding, blocks received means it understood a
     * peer that told it. */
    kprintf("tcp: sack blocks %u sent, %u received; window updates %u, acks unsent %u\n",
            t->sack_blocks_sent, t->sack_blocks_received, t->window_updates, t->acks_unsent);
}

void knet_poll_locked(void (*poll)(void)) {
    bool took = !klock_held() && klock_enter();
    if (poll != NULL) {
        poll();
    } else {
        virtio_net_poll(&knet.nif);
    }
    knet_tick();
    if (took) {
        klock_exit(true);
    }
}

int knet_wait_address(uint32_t timeout_ms) {
    uint64_t deadline = timer_ns() / 1000000u + timeout_ms;
    while (knet.nif.ip == 0) {
        if (timer_ns() / 1000000u >= deadline) {
            return KERR_TIMEDOUT;
        }
        /* Waiting with interrupts on, so the frame that carries the lease
         * can actually arrive. The ARM project had an `irq_wait` for this;
         * here it is the one instruction, because nothing else is needed:
         * the device's interrupt and the tick both wake it. */
        trap_wait_for_interrupt();
        knet_poll_locked(NULL);
    }
    return KERR_OK;
}

struct netif *knet_interface(void) {
    return &knet.nif;
}

struct tcp_stack *knet_tcp(void) {
    return &knet.tcp;
}
