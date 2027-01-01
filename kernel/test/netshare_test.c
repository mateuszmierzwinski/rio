/* Internet connection sharing and the firewall (plan K11.4, K11.5): a
 * computer on the shared interface reaches the world under the uplink's
 * address and is answered, is given an address by this host, and nothing
 * comes in that no rule or conversation allows. */
#include "core/net/net.h"
#include "core/net/net_dhcpd.h"
#include "core/net/net_filter.h"
#include "core/net/net_internal.h"
#include "core/net/net_share.h"

#include <stdio.h>
#include <stdlib.h>

#include "core/errno.h"
#include "ktest.h"
#include "net_frames.h"

static const uint8_t mac_up[6] = {0x02, 0x4d, 0x4b, 0x00, 0x00, 0x01};
static const uint8_t mac_in[6] = {0x02, 0x4d, 0x4b, 0x00, 0x00, 0x02};
static const uint8_t mac_gw[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static const uint8_t mac_pc[6] = {0x52, 0x55, 0x0b, 0x00, 0x02, 0x02};
static const uint8_t everybody[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

#define ADDR_UP  IP4(10, 0, 2, 15)
#define GW       IP4(10, 0, 2, 2)
#define ADDR_IN  IP4(10, 42, 1, 1)
#define PC       IP4(10, 42, 1, 10)
#define WORLD    IP4(8, 8, 8, 8)

static struct capture cap_up, cap_in;
static struct netif up, in;
static struct net_share share;
static struct net_filter filter;
static struct net_dhcpd giver;
static int heard;

static void on_datagram(void *self, struct netif *nif, const struct udp_datagram *d) {
    (void)self, (void)nif, (void)d;
    heard++;
}

static const struct udp_handler listener = {.receive = on_datagram};

/* Tells `nif` a neighbour's hardware address by an ARP reply. */
static void learn(struct netif *nif, const uint8_t *our, const uint8_t *their, ip4_t ip) {
    uint8_t f[ETH_FRAME_MAX];
    uint8_t *a = f + 14;
    memcpy(f, our, 6), memcpy(f + 6, their, 6);
    fp16(f + 12, 0x0806);
    fp16(a, 1), fp16(a + 2, 0x0800), a[4] = 6, a[5] = 4, fp16(a + 6, 2);
    memcpy(a + 8, their, 6), fp32(a + 14, ip);
    memcpy(a + 18, our, 6), fp32(a + 24, nif->ip);
    (void)arp_request(nif, ip);
    net_input(nif, f, 42);
}

static void fresh(void) {
    struct netdev_port dev_up = {.send = capture_send, .self = &cap_up};
    struct netdev_port dev_in = {.send = capture_send, .self = &cap_in};
    struct net_events ev = {0};
    memset(&share, 0, sizeof share), memset(&filter, 0, sizeof filter), memset(&giver, 0, sizeof giver);
    heard = 0;
    net_init(&up, mac_up, &dev_up, &ev);
    net_attach(&up, &in, "eth1", mac_in, &dev_in);
    up.ip = ADDR_UP, up.mask = IP4(255, 255, 255, 0), up.gateway = GW;
    in.ip = ADDR_IN, in.mask = IP4(255, 255, 255, 0), in.shares = true;
    net_share_attach(&up, &share);
    net_filter_attach(&up, &filter);
    share.on = true, share.uplink = &up;
    net_tick(&up, 1000), net_tick(&in, 1000);
    learn(&up, mac_up, mac_gw, GW);
    learn(&in, mac_in, mac_pc, PC);
    memset(&cap_up, 0, sizeof cap_up), memset(&cap_in, 0, sizeof cap_in);
}

/* Whether the transport checksum of a captured TCP or UDP frame is right. */
static bool sum_is_right(const uint8_t *f, uint32_t len) {
    uint8_t ph[12];
    uint32_t l4 = len - F_L4;
    memcpy(ph, f + F_IP + 12, 8);
    ph[8] = 0, ph[9] = f[F_IP + 9];
    fp16(ph + 10, (uint16_t)l4);
    return net_checksum(f + F_L4, l4, net_sum(ph, 12, 0)) == 0 && net_checksum(f + F_IP, 20, 0) == 0;
}

static uint32_t tcp_syn(uint8_t *f, const uint8_t *dst_mac, const uint8_t *src_mac, ip4_t src, ip4_t dst,
                        uint16_t sport, uint16_t dport, uint8_t flags) {
    uint8_t *t = frame_ip(f, dst_mac, src_mac, src, dst, 6, 20);
    uint8_t ph[12];
    memset(t, 0, 20);
    fp16(t, sport), fp16(t + 2, dport), fp32(t + 4, 1000);
    t[12] = 0x50, t[13] = flags;
    fp16(t + 14, 8192);
    fp32(ph, src), fp32(ph + 4, dst), ph[8] = 0, ph[9] = 6, fp16(ph + 10, 20);
    fp16(t + 16, net_checksum(t, 20, net_sum(ph, 12, 0)));
    return F_L4 + 20;
}

static uint32_t ping(uint8_t *f, const uint8_t *dst_mac, const uint8_t *src_mac, ip4_t src, ip4_t dst, uint8_t type,
                     uint16_t id) {
    uint8_t *ic = frame_ip(f, dst_mac, src_mac, src, dst, 1, 16);
    memset(ic, 0, 16);
    ic[0] = type;
    fp16(ic + 4, id), fp16(ic + 6, 3);
    fp16(ic + 2, net_checksum(ic, 16, 0));
    return F_L4 + 16;
}

static void test_a_datagram_from_inside_leaves_under_the_uplinks_address(void) {
    uint8_t f[ETH_FRAME_MAX];
    const uint8_t *out = cap_up.frame[0];
    fresh();
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 1 && cap_in.n == 0 && share.passed_out == 1);
    KTEST_CHECK(memcmp(out, mac_gw, 6) == 0 && memcmp(out + 6, mac_up, 6) == 0);
    KTEST_CHECK(fg32(out + F_IP + 12) == ADDR_UP && fg32(out + F_IP + 16) == WORLD && out[F_IP + 8] == 63);
    KTEST_CHECK(fg16(out + F_L4) >= SHARE_PORT_LO && fg16(out + F_L4 + 2) == 53);
    KTEST_CHECK(sum_is_right(out, cap_up.len[0]) && memcmp(out + F_DATA, "ask", 3) == 0);
    KTEST_CHECK(net_share_flows(&share, up.now_ms) == 1);
}

static void test_the_answer_goes_back_to_the_computer_that_asked(void) {
    uint8_t f[ETH_FRAME_MAX];
    const uint8_t *back = cap_in.frame[0];
    uint16_t worn;
    fresh();
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    worn = fg16(cap_up.frame[0] + F_L4);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, WORLD, ADDR_UP, 53, worn, "told", 4));
    KTEST_CHECK(cap_in.n == 1 && share.passed_in == 1 && memcmp(back, mac_pc, 6) == 0);
    KTEST_CHECK(fg32(back + F_IP + 12) == WORLD && fg32(back + F_IP + 16) == PC && fg16(back + F_L4 + 2) == 5555);
    KTEST_CHECK(sum_is_right(back, cap_in.len[0]) && memcmp(back + F_DATA, "told", 4) == 0);
    /* a second datagram of the same conversation wears the same port */
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "more", 4));
    KTEST_CHECK(cap_up.n == 2 && fg16(cap_up.frame[1] + F_L4) == worn);
}

static void test_nothing_comes_in_that_was_not_asked_for(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint16_t worn;
    fresh();
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    worn = fg16(cap_up.frame[0] + F_L4);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, IP4(9, 9, 9, 9), ADDR_UP, 53, worn, "x", 1)); /* another host */
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, WORLD, ADDR_UP, 54, worn, "x", 1));           /* another port */
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, WORLD, ADDR_UP, 53, (uint16_t)(worn + 1), "x", 1));
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, WORLD, PC, 53, 5555, "x", 1)); /* straight at the inside */
    KTEST_CHECK(cap_in.n == 0 && share.passed_in == 0);
}

static void test_a_connection_and_a_ping_pass_both_ways(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint16_t worn;
    fresh();
    net_input(&in, f, tcp_syn(f, mac_in, mac_pc, PC, WORLD, 40000, 443, 0x02));
    KTEST_CHECK(cap_up.n == 1 && sum_is_right(cap_up.frame[0], cap_up.len[0]));
    worn = fg16(cap_up.frame[0] + F_L4);
    net_input(&up, f, tcp_syn(f, mac_up, mac_gw, WORLD, ADDR_UP, 443, worn, 0x12));
    KTEST_CHECK(cap_in.n == 1 && sum_is_right(cap_in.frame[0], cap_in.len[0]));
    KTEST_CHECK(fg16(cap_in.frame[0] + F_L4 + 2) == 40000 && cap_in.frame[0][F_L4 + 13] == 0x12);
    net_input(&in, f, ping(f, mac_in, mac_pc, PC, WORLD, 8, 77));
    KTEST_CHECK(cap_up.n == 2 && cap_up.frame[1][F_L4] == 8 && net_checksum(cap_up.frame[1] + F_L4, 16, 0) == 0);
    worn = fg16(cap_up.frame[1] + F_L4 + 4);
    net_input(&up, f, ping(f, mac_up, mac_gw, WORLD, ADDR_UP, 0, worn));
    KTEST_CHECK(cap_in.n == 2 && fg16(cap_in.frame[1] + F_L4 + 4) == 77);
    KTEST_CHECK(net_checksum(cap_in.frame[1] + F_L4, 16, 0) == 0 && fg32(cap_in.frame[1] + F_IP + 16) == PC);
}

static void test_with_sharing_off_nothing_is_passed(void) {
    uint8_t f[ETH_FRAME_MAX];
    fresh();
    share.on = false;
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 0 && in.stats.drop_not_ours == 1);
    share.on = true, in.shares = false; /* on, but this interface is not one of the shared */
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 0);
}

static void test_what_cannot_be_passed_is_refused(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint32_t len;
    fresh();
    len = frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3);
    f[F_IP + 8] = 1, fp16(f + F_IP + 10, 0), fp16(f + F_IP + 10, net_checksum(f + F_IP, 20, 0));
    net_input(&in, f, len); /* at the end of its hops */
    net_input(&in, f, ping(f, mac_in, mac_pc, PC, WORLD, 0, 5)); /* a reply nobody asked this way */
    up.no_carrier = true;
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 0 && share.refused == 3);
}

static void test_a_gated_interface_passes_only_the_admitted(void) {
    uint8_t f[ETH_FRAME_MAX];
    fresh();
    in.gated = true;
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 0 && share.held == 1 && share.refused == 0); /* held back, and nothing said */
    KTEST_CHECK(net_udp_bind(&up, 5000, &listener) == KERR_OK);
    heard = 0;
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, ADDR_IN, 4000, 5000, "hi", 2));
    KTEST_CHECK(heard == 1 && share.held == 1); /* this host itself (its welcome page) is reached before admission */
    KTEST_CHECK(!net_share_admitted(&share, PC) && net_share_admit(&share, PC) && net_share_admit(&share, PC));
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 1 && share.held == 1); /* admitted: it passes as any shared computer does */
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC + 1u, WORLD, 5555, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 1 && share.held == 2); /* its neighbour is not */
    net_share_forget(&share, PC);
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5556, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 1 && share.held == 3);
    in.gated = false;
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5557, 53, "ask", 3));
    KTEST_CHECK(cap_up.n == 2); /* the gate open: everybody passes */
}

static void test_no_more_are_admitted_than_there_is_room_for(void) {
    fresh();
    KTEST_CHECK(!net_share_admit(&share, 0) && !net_share_admitted(&share, 0));
    for (uint32_t i = 0; i < SHARE_ADMITTED; i++) {
        KTEST_CHECK(net_share_admit(&share, PC + i));
    }
    KTEST_CHECK(!net_share_admit(&share, PC + SHARE_ADMITTED) && net_share_admit(&share, PC + 3u));
    net_share_forget_all(&share);
    KTEST_CHECK(!net_share_admitted(&share, PC) && net_share_admit(&share, PC + SHARE_ADMITTED));
}

static void test_the_host_itself_is_still_reached_from_inside(void) {
    uint8_t f[ETH_FRAME_MAX];
    fresh();
    KTEST_CHECK(net_udp_bind(&up, 5000, &listener) == KERR_OK);
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, ADDR_IN, 4000, 5000, "hi", 2));
    KTEST_CHECK(heard == 1 && cap_up.n == 0);
}

static void test_a_conversation_left_alone_is_forgotten(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint16_t worn;
    fresh();
    net_input(&in, f, frame_udp(f, mac_in, mac_pc, PC, WORLD, 5555, 53, "ask", 3));
    worn = fg16(cap_up.frame[0] + F_L4);
    net_tick(&up, 1000 + 121000);
    KTEST_CHECK(net_share_flows(&share, up.now_ms) == 0);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, WORLD, ADDR_UP, 53, worn, "late", 4));
    KTEST_CHECK(cap_in.n == 0);
}

/* ── the address giver ─────────────────────────────────────────────── */

static uint32_t dhcp_from_pc(uint8_t *f, uint8_t type, ip4_t wanted, ip4_t server) {
    uint8_t m[300];
    uint32_t at = 240;
    memset(m, 0, sizeof m);
    m[0] = 1, m[1] = 1, m[2] = 6;
    fp32(m + 4, 0xabcd1234);
    memcpy(m + 28, mac_pc, 6);
    fp32(m + 236, 0x63825363);
    m[at++] = 53, m[at++] = 1, m[at++] = type;
    if (wanted != 0) {
        m[at++] = 50, m[at++] = 4, fp32(m + at, wanted), at += 4;
    }
    if (server != 0) {
        m[at++] = 54, m[at++] = 4, fp32(m + at, server), at += 4;
    }
    m[at] = 255;
    return frame_udp(f, everybody, mac_pc, 0, IP4_BROADCAST, 68, 67, m, sizeof m);
}

/* The value of a 4-byte option in a captured reply, 0 when it is absent. */
static uint32_t reply_option(const uint8_t *frame, uint8_t code) {
    const uint8_t *m = frame + F_DATA;
    for (uint32_t at = 240; at < 300 && m[at] != 255;) {
        if (m[at] == code) {
            return m[at + 1] == 4 ? fg32(m + at + 2) : m[at + 2];
        }
        at += 2u + m[at + 1];
    }
    return 0;
}

static void giver_on(void) {
    fresh();
    giver = (struct net_dhcpd){.on = true, .first = IP4(10, 42, 1, 10), .dns = IP4(1, 1, 1, 1), .lease_s = 3600};
    in.dhcpd = &giver;
}

static void test_a_computer_is_offered_and_given_an_address(void) {
    uint8_t f[ETH_FRAME_MAX];
    const uint8_t *offer = cap_in.frame[0], *ack = cap_in.frame[1];
    giver_on();
    net_input(&in, f, dhcp_from_pc(f, 1, 0, 0));
    KTEST_CHECK(cap_in.n == 1 && cap_up.n == 0 && frame_is_udp(offer, cap_in.len[0], 68));
    KTEST_CHECK(offer[F_DATA] == 2 && fg32(offer + F_DATA + 4) == 0xabcd1234 && fg32(offer + F_DATA + 16) == PC);
    KTEST_CHECK(reply_option(offer, 53) == 2 && reply_option(offer, 54) == ADDR_IN && reply_option(offer, 3) == ADDR_IN);
    KTEST_CHECK(reply_option(offer, 1) == IP4(255, 255, 255, 0) && reply_option(offer, 6) == IP4(1, 1, 1, 1));
    net_input(&in, f, dhcp_from_pc(f, 3, PC, ADDR_IN));
    KTEST_CHECK(cap_in.n == 2 && reply_option(ack, 53) == 5 && fg32(ack + F_DATA + 16) == PC);
    KTEST_CHECK(reply_option(ack, 51) == 3600 && net_dhcpd_leases(&giver, in.now_ms) == 1);
    net_input(&in, f, dhcp_from_pc(f, 1, 0, 0)); /* asking again: the same address */
    KTEST_CHECK(cap_in.n == 3 && fg32(cap_in.frame[2] + F_DATA + 16) == PC);
}

/* The text of an option in a captured reply into `out` (room 40); its length, 0 when it is absent. */
static uint32_t reply_text(const uint8_t *frame, uint8_t code, char *out) {
    const uint8_t *m = frame + F_DATA;
    for (uint32_t at = 240; at < 300 && m[at] != 255;) {
        if (m[at] == code && m[at + 1] < 40) {
            memcpy(out, m + at + 2, m[at + 1]);
            out[m[at + 1]] = '\0';
            return m[at + 1];
        }
        at += 2u + m[at + 1];
    }
    return 0;
}

static void test_a_gated_interface_tells_where_its_welcome_page_is(void) {
    uint8_t f[ETH_FRAME_MAX];
    char page[40] = "";
    giver_on();
    net_input(&in, f, dhcp_from_pc(f, 1, 0, 0));
    KTEST_CHECK(reply_text(cap_in.frame[0], 114, page) == 0); /* no gate: no page is named */
    in.gated = true;
    net_input(&in, f, dhcp_from_pc(f, 1, 0, 0));
    KTEST_CHECK(reply_text(cap_in.frame[1], 114, page) != 0 && strcmp(page, "http://10.42.1.1/") == 0);
    KTEST_CHECK(reply_option(cap_in.frame[1], 6) == IP4(1, 1, 1, 1) && reply_option(cap_in.frame[1], 51) == 3600);
}

static void test_an_address_not_held_for_the_asker_is_refused(void) {
    uint8_t f[ETH_FRAME_MAX];
    giver_on();
    net_input(&in, f, dhcp_from_pc(f, 3, IP4(10, 42, 1, 99), 0));
    KTEST_CHECK(cap_in.n == 1 && reply_option(cap_in.frame[0], 53) == 6);
    net_input(&in, f, dhcp_from_pc(f, 1, 0, 0));
    net_input(&in, f, dhcp_from_pc(f, 3, PC, IP4(10, 42, 1, 200))); /* it chose another server */
    KTEST_CHECK(cap_in.n == 2 && net_dhcpd_leases(&giver, in.now_ms) == 0);
}

static void test_the_giver_is_silent_when_off_or_fed_nonsense(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint32_t len;
    giver_on();
    len = dhcp_from_pc(f, 1, 0, 0);
    net_input(&up, f, len); /* the uplink has no giver */
    f[F_DATA + 236] = 0;    /* no magic */
    net_input(&in, f, len);
    net_input(&in, f, frame_udp(f, everybody, mac_pc, 0, IP4_BROADCAST, 68, 67, "short", 5));
    giver.on = false;
    net_input(&in, f, dhcp_from_pc(f, 1, 0, 0));
    KTEST_CHECK(cap_in.n == 0 && cap_up.n == 0);
}

/* ── the firewall ──────────────────────────────────────────────────── */

static void test_the_firewall_opens_only_the_ports_allowed(void) {
    uint8_t f[ETH_FRAME_MAX];
    fresh();
    filter.on = true;
    KTEST_CHECK(net_filter_allow(&filter, 6, 22, 22) == KERR_OK);
    net_input(&up, f, tcp_syn(f, mac_up, mac_gw, GW, ADDR_UP, 50000, 22, 0x02));
    KTEST_CHECK(filter.refused == 0);
    net_input(&up, f, tcp_syn(f, mac_up, mac_gw, GW, ADDR_UP, 50000, 80, 0x02));
    KTEST_CHECK(filter.refused == 1);
    net_input(&up, f, tcp_syn(f, mac_up, mac_gw, GW, ADDR_UP, 80, 50000, 0x12)); /* an answer to our own */
    net_input(&up, f, tcp_syn(f, mac_up, mac_gw, GW, ADDR_UP, 80, 50000, 0x10));
    KTEST_CHECK(filter.refused == 1);
    KTEST_CHECK(net_filter_allow(&filter, 1, 1, 1) == KERR_INVAL && net_filter_allow(&filter, 6, 9, 8) == KERR_INVAL);
}

static void test_a_datagram_comes_in_for_an_open_port_or_as_an_answer(void) {
    uint8_t f[ETH_FRAME_MAX];
    fresh();
    filter.on = true;
    KTEST_CHECK(net_udp_bind(&up, 5000, &listener) == KERR_OK && net_udp_bind(&up, 6000, &listener) == KERR_OK);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, GW, ADDR_UP, 53, 5000, "x", 1));
    KTEST_CHECK(heard == 0 && filter.refused == 1);
    KTEST_CHECK(net_udp_send(&up, GW, 5000, 53, "ask", 3) == KERR_OK);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, GW, ADDR_UP, 53, 5000, "x", 1));
    KTEST_CHECK(heard == 1);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, GW, ADDR_UP, 54, 5000, "x", 1)); /* not from where it went */
    KTEST_CHECK(heard == 1 && filter.refused == 2);
    KTEST_CHECK(net_filter_allow(&filter, 17, 6000, 6010) == KERR_OK);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, GW, ADDR_UP, 9, 6000, "x", 1));
    KTEST_CHECK(heard == 2);
    net_filter_clear(&filter);
    net_input(&up, f, frame_udp(f, mac_up, mac_gw, GW, ADDR_UP, 9, 6000, "x", 1));
    KTEST_CHECK(heard == 2);
}

static void test_ping_is_answered_only_when_allowed_and_inside_is_trusted(void) {
    uint8_t f[ETH_FRAME_MAX];
    fresh();
    filter.on = true;
    net_input(&up, f, ping(f, mac_up, mac_gw, GW, ADDR_UP, 8, 5));
    KTEST_CHECK(cap_up.n == 0 && filter.refused == 1);
    filter.ping = true;
    net_input(&up, f, ping(f, mac_up, mac_gw, GW, ADDR_UP, 8, 5));
    KTEST_CHECK(cap_up.n == 1);
    filter.ping = false;
    net_input(&in, f, ping(f, mac_in, mac_pc, PC, ADDR_IN, 8, 5));
    KTEST_CHECK(cap_in.n == 1 && filter.refused == 1);
    filter.on = false;
    net_input(&up, f, ping(f, mac_up, mac_gw, GW, ADDR_UP, 8, 5));
    KTEST_CHECK(cap_up.n == 2);
}

static void test_the_firewall_holds_over_ipv6_too(void) {
    uint8_t tcp[20] = {0}, udp[8] = {0}, echo[8] = {128}, solicit[24] = {135};
    fresh();
    filter.on = true;
    KTEST_CHECK(net_filter_allow(&filter, 6, 22, 22) == KERR_OK);
    fp16(tcp + 2, 22), tcp[13] = 0x02;
    KTEST_CHECK(net_filter_admits6(&up, 6, tcp, sizeof tcp));
    fp16(tcp + 2, 8088);
    KTEST_CHECK(!net_filter_admits6(&up, 6, tcp, sizeof tcp));
    fp16(udp + 2, 9910);
    KTEST_CHECK(!net_filter_admits6(&up, 17, udp, sizeof udp) && !net_filter_admits6(&up, 58, echo, sizeof echo));
    KTEST_CHECK(net_filter_admits6(&up, 58, solicit, sizeof solicit)); /* neighbours are still found */
    KTEST_CHECK(!net_filter_admits6(&up, 47, tcp, sizeof tcp) && filter.refused == 4);
    KTEST_CHECK(net_filter_admits6(&in, 6, tcp, sizeof tcp)); /* the shared side is its own */
    filter.ping = true, filter.on = true;
    KTEST_CHECK(net_filter_admits6(&up, 58, echo, sizeof echo));
}

int main(void) {
    KTEST_RUN(test_a_datagram_from_inside_leaves_under_the_uplinks_address);
    KTEST_RUN(test_the_answer_goes_back_to_the_computer_that_asked);
    KTEST_RUN(test_nothing_comes_in_that_was_not_asked_for);
    KTEST_RUN(test_a_connection_and_a_ping_pass_both_ways);
    KTEST_RUN(test_with_sharing_off_nothing_is_passed);
    KTEST_RUN(test_a_gated_interface_passes_only_the_admitted);
    KTEST_RUN(test_no_more_are_admitted_than_there_is_room_for);
    KTEST_RUN(test_what_cannot_be_passed_is_refused);
    KTEST_RUN(test_the_host_itself_is_still_reached_from_inside);
    KTEST_RUN(test_a_conversation_left_alone_is_forgotten);
    KTEST_RUN(test_a_computer_is_offered_and_given_an_address);
    KTEST_RUN(test_a_gated_interface_tells_where_its_welcome_page_is);
    KTEST_RUN(test_an_address_not_held_for_the_asker_is_refused);
    KTEST_RUN(test_the_giver_is_silent_when_off_or_fed_nonsense);
    KTEST_RUN(test_the_firewall_opens_only_the_ports_allowed);
    KTEST_RUN(test_a_datagram_comes_in_for_an_open_port_or_as_an_answer);
    KTEST_RUN(test_ping_is_answered_only_when_allowed_and_inside_is_trusted);
    KTEST_RUN(test_the_firewall_holds_over_ipv6_too);
    return ktest_failures();
}
