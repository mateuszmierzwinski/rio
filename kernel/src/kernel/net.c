#include "arch/riscv/trap.h"
#include "kernel/net.h"

#include "core/console.h"
#include "core/net/net_internal.h"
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
    struct tcp_stack tcp;
    uint64_t last_tick_ns;
    uint32_t pings_sent;
    uint32_t pings_answered;
    ip4_t pinged;
    uint32_t net_ticks;
    uint64_t next_ping_ms;
};

static struct knet knet;

/* **One network at a time** (plan K10.6): the stack has one interface, and
 * it is carried by the wired card or, when a program asks, by another
 * device (the Wi-Fi adapter). Each carrier's device hands its frames to a
 * sink of its own; only the one that carries now is listened to. Having
 * both at once is the second interface's work (plan K11.1). */
enum { CARRIER_WIRED = 0, CARRIER_OTHER = 1 };
static const int carrier_tag[2] = {CARRIER_WIRED, CARRIER_OTHER};
static int carrier = CARRIER_WIRED;
static struct {
    uint8_t mac[ETH_ALEN];
    struct netdev_port dev;
    bool fixed; /* its address was set, not leased: put back as it was */
    ip4_t ip, mask, gateway, dns;
} wired;

static void on_frame(void *self, const uint8_t *frame, uint32_t len) {
    if (*(const int *)self == carrier) {
        net_input(&knet.nif, frame, len);
    }
}

/* A resolver the command line named, which outlives any lease: a lease
 * that arrives later would otherwise overwrite it, and the override is
 * there precisely because the lease's resolver is not wanted. */
static ip4_t dns_override;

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
    if (nif == &knet.nif && dns_override != 0 && knet.nif.dns != dns_override) {
        knet.nif.dns = dns_override;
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
    net_tick(&k->nif, now_ns / 1000000u);
    if (k->second_attached) {
        net_tick(&k->second, now_ns / 1000000u);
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
    for (uint32_t i = 0; i < ETH_ALEN; i++) {
        wired.mac[i] = mac[i];
    }
    wired.dev = *dev;
    return (struct frame_sink){.frame = on_frame, .self = (void *)(uintptr_t)&carrier_tag[CARRIER_WIRED]};
}

/* The interface on a carrier's device, asking that network for an address. */
static void carry_on(int which, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    uint32_t xid = 0;
    carrier = which;
    net_rebind(&knet.nif, mac, dev);
    random_fill(&xid, sizeof xid);
    knet.nif.now_ms = timer_ns() / 1000000u;
    knet.pings_sent = PING_COUNT; /* the boot's pings are the boot's */
    dhcp_start(&knet.nif, xid);
}

/* The address that was set, in force on whatever device carries now, and
 * said to the neighbours: they still hold the other device's hardware
 * address for it. */
static void keep_the_set_address(int which, const uint8_t mac[ETH_ALEN], const struct netdev_port *dev) {
    carrier = which;
    net_rebind(&knet.nif, mac, dev);
    knet.nif.now_ms = timer_ns() / 1000000u;
    knet.nif.ip = wired.ip, knet.nif.mask = wired.mask, knet.nif.gateway = wired.gateway, knet.nif.dns = wired.dns;
    (void)arp_request(&knet.nif, knet.nif.ip);
    if (knet.nif.gateway != 0) {
        (void)arp_request(&knet.nif, knet.nif.gateway);
    }
}

struct frame_sink knet_carry_over(const uint8_t mac[ETH_ALEN], const struct netdev_port *dev, bool keep_address) {
    if (carrier == CARRIER_WIRED) {
        wired.fixed = knet.nif.dhcp.state == DHCP_OFF && knet.nif.ip != 0;
        wired.ip = knet.nif.ip, wired.mask = knet.nif.mask, wired.gateway = knet.nif.gateway, wired.dns = knet.nif.dns;
    }
    if (keep_address && wired.fixed) {
        keep_the_set_address(CARRIER_OTHER, mac, dev);
    } else {
        carry_on(CARRIER_OTHER, mac, dev);
    }
    kprintf("net: the network is now carried by another device (%02x:%02x:%02x:.., %s)\n", mac[0], mac[1], mac[2],
            keep_address && wired.fixed ? "the set address kept" : "asking by DHCP");
    return (struct frame_sink){.frame = on_frame, .self = (void *)(uintptr_t)&carrier_tag[CARRIER_OTHER]};
}

void knet_carry_back(void) {
    if (carrier == CARRIER_WIRED || !stack_is_up) {
        return;
    }
    if (wired.fixed) {
        keep_the_set_address(CARRIER_WIRED, wired.mac, &wired.dev);
    } else {
        carry_on(CARRIER_WIRED, wired.mac, &wired.dev);
    }
    kprintf("net: the network is carried by the wired card again (%s)\n", wired.fixed ? "its set address" : "asking by DHCP");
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
    return (struct frame_sink){.frame = on_second_frame, .self = NULL};
}

void knet_second_cable(bool in) {
    uint32_t xid = 0;
    if (!knet.second_attached) {
        return;
    }
    /* what the port knew is of the network that was there before */
    net_rebind(&knet.second, knet.second_mac, &knet.second_dev);
    knet.second.now_ms = timer_ns() / 1000000u;
    if (in) {
        random_fill(&xid, sizeof xid);
        dhcp_start(&knet.second, xid);
    }
}

struct netif *knet_second(void) {
    return knet.second_attached ? &knet.second : NULL;
}

ip4_t knet_resolver(void) {
    if (knet.nif.dns != 0 || !knet.second_attached) {
        return knet.nif.dns;
    }
    return knet.second.dns;
}

bool knet_carried_by_another(void) {
    return carrier != CARRIER_WIRED;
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
    uint64_t ms = net_sooner(net_next_deadline_ms(&knet.nif), tcp_next_deadline_ms(&knet.tcp));
    if (knet.second_attached) {
        ms = net_sooner(ms, net_next_deadline_ms(&knet.second));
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
