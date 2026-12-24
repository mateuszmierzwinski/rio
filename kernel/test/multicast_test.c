/* IPv4 multicast and IGMPv2 against crafted and hostile frames: what is
 * heard only once a group is joined, what a join, a query and a leave put
 * on the wire, and what a group must never be used for (an echo amplifier,
 * a report flood, a source address). */
#include "core/net/net.h"

#include <stdio.h>
#include <stdlib.h>

#include "core/errno.h"
#include "ktest.h"
#include "net_frames.h"

#define MDNS      IP4(224, 0, 0, 251)
#define SAME_MAC  IP4(224, 128, 0, 251) /* another group on mDNS's MAC */
#define ROUTER    IP4(10, 0, 2, 2)
#define US        IP4(10, 0, 2, 15)
#define IGMP      2u
#define QUERY     0x11u
#define REPORT    0x16u
#define LEAVE     0x17u

static const uint8_t our_mac[6] = {0x02, 0x4d, 0x4b, 0x00, 0x00, 0x01};
static const uint8_t gw_mac[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static const uint8_t mdns_mac[6] = {0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb};
static const uint8_t hosts_mac[6] = {0x01, 0x00, 0x5e, 0x00, 0x00, 0x01};
static const uint8_t routers_mac[6] = {0x01, 0x00, 0x5e, 0x00, 0x00, 0x02};

static struct capture cap;
static struct netif nif;
static struct udp_datagram got;
static int got_n;

static void record(void *self, struct netif *n, const struct udp_datagram *d) {
    (void)self;
    (void)n;
    got = *d;
    got_n++;
}

static void configured(void) {
    struct netdev_port dev = {.send = capture_send, .self = &cap};
    struct net_events ev = {0};
    struct udp_handler h = {.receive = record};
    memset(&cap, 0, sizeof cap);
    got_n = 0;
    net_init(&nif, our_mac, &dev, &ev);
    nif.ip = US;
    nif.mask = IP4(255, 255, 255, 0);
    nif.gateway = ROUTER;
    net_tick(&nif, 1000);
    (void)net_udp_bind(&nif, 5353, &h);
}

static void joined(void) {
    configured();
    (void)net_group_join(&nif, MDNS);
    net_tick(&nif, 2000); /* past the join's second report */
    cap.n = 0;
}

static void hear(const uint8_t *mac, ip4_t dst) {
    uint8_t f[ETH_FRAME_MAX];
    net_input(&nif, f, frame_udp(f, mac, gw_mac, ROUTER, dst, 5353, 5353, "mdns", 4));
}

/* An IGMP message of `type` about `group`, sent to `dst`; returns its length. */
static uint32_t igmp_frame(uint8_t *f, const uint8_t *mac, ip4_t dst, uint8_t type, ip4_t group) {
    uint8_t *m = frame_ip(f, mac, gw_mac, ROUTER, dst, IGMP, 8);
    memset(m, 0, 8);
    m[0] = type;
    m[1] = 100;
    fp32(m + 4, group);
    fp16(m + 2, net_checksum(m, 8, 0));
    return 14 + 20 + 8;
}

static void query(const uint8_t *mac, ip4_t dst, ip4_t group) {
    uint8_t f[ETH_FRAME_MAX];
    net_input(&nif, f, igmp_frame(f, mac, dst, QUERY, group));
}

/* Whether sent frame i is a sound IGMP message of `type` about `group`,
 * to `mac`: TTL 1, the Router Alert option, both checksums right. */
static bool sent_igmp(uint32_t i, const uint8_t *mac, uint8_t type, ip4_t group) {
    const uint8_t *f = cap.frame[i], *ip = f + 14, *m = ip + 24;
    return cap.len[i] == 14 + 24 + 8 && memcmp(f, mac, 6) == 0 && ip[0] == 0x46 && ip[8] == 1 && ip[9] == IGMP &&
           fg32(ip + 12) == US && fg32(ip + 20) == 0x94040000u && net_checksum(ip, 24, 0) == 0 &&
           m[0] == type && fg32(m + 4) == group && net_checksum(m, 8, 0) == 0;
}

static void test_a_group_is_deaf_until_joined(void) {
    configured();
    hear(mdns_mac, MDNS);
    KTEST_CHECK(got_n == 0 && nif.stats.drop_not_ours == 1);
    hear(our_mac, MDNS); /* to our own MAC, still nobody's group */
    KTEST_CHECK(got_n == 0 && nif.stats.drop_not_ours == 2);
}

static void test_a_join_announces_and_hears(void) {
    configured();
    KTEST_CHECK(net_group_join(&nif, MDNS) == KERR_OK);
    KTEST_CHECK(cap.n == 1 && sent_igmp(0, mdns_mac, REPORT, MDNS));
    KTEST_CHECK(fg32(cap.frame[0] + 14 + 16) == MDNS);
    KTEST_CHECK(net_group_joined(&nif, MDNS) && !net_group_joined(&nif, SAME_MAC));
    hear(mdns_mac, MDNS);
    KTEST_CHECK(got_n == 1 && got.dst == MDNS && got.len == 4 && memcmp(got.data, "mdns", 4) == 0);
}

static void test_the_join_reports_once_more(void) {
    configured();
    (void)net_group_join(&nif, MDNS);
    KTEST_CHECK(net_next_deadline_ms(&nif) == 1500);
    net_tick(&nif, 1499);
    KTEST_CHECK(cap.n == 1);
    net_tick(&nif, 1500);
    KTEST_CHECK(cap.n == 2 && sent_igmp(1, mdns_mac, REPORT, MDNS));
    net_tick(&nif, 9000);
    KTEST_CHECK(cap.n == 2 && net_next_deadline_ms(&nif) == 0);
}

static void test_another_group_on_the_same_mac_is_not_ours(void) {
    joined();
    hear(mdns_mac, SAME_MAC);
    KTEST_CHECK(got_n == 0 && nif.stats.drop_not_ours == 1);
}

static void test_a_query_is_answered_from_the_tick(void) {
    joined();
    (void)net_group_join(&nif, IP4(239, 1, 2, 3));
    net_tick(&nif, 5000);
    cap.n = 0;
    query(hosts_mac, IP4_ALL_HOSTS, 0);
    KTEST_CHECK(cap.n == 0 && net_next_deadline_ms(&nif) == 5100);
    net_tick(&nif, 5100);
    KTEST_CHECK(cap.n == 1 && sent_igmp(0, mdns_mac, REPORT, MDNS));
    net_tick(&nif, 5200);
    KTEST_CHECK(cap.n == 2 && fg32(cap.frame[1] + 14 + 24 + 4) == IP4(239, 1, 2, 3));
}

static void test_a_query_for_one_group_asks_that_group(void) {
    joined();
    (void)net_group_join(&nif, IP4(239, 1, 2, 3));
    net_tick(&nif, 5000);
    cap.n = 0;
    query(mdns_mac, MDNS, MDNS);
    net_tick(&nif, 6000);
    KTEST_CHECK(cap.n == 1 && sent_igmp(0, mdns_mac, REPORT, MDNS));
}

static void test_a_query_flood_is_not_a_report_flood(void) {
    joined();
    for (int i = 0; i < 1000; i++) {
        query(hosts_mac, IP4_ALL_HOSTS, 0);
    }
    KTEST_CHECK(cap.n == 0);
    net_tick(&nif, 3000);
    KTEST_CHECK(cap.n == 1);
}

static void test_hostile_igmp_is_dropped(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint32_t len;
    joined();
    query(hosts_mac, IP4_ALL_HOSTS, MDNS);      /* one group's query to all hosts */
    query(mdns_mac, MDNS, 0);                   /* a general query to one group */
    query(mdns_mac, MDNS, IP4(239, 9, 9, 9));   /* about a group we never joined */
    KTEST_CHECK(net_next_deadline_ms(&nif) == 0 && nif.stats.drop_not_ours == 3);
    len = igmp_frame(f, hosts_mac, IP4_ALL_HOSTS, QUERY, 0);
    f[len - 1] ^= 0x55;
    net_input(&nif, f, len);
    KTEST_CHECK(net_next_deadline_ms(&nif) == 0 && nif.stats.drop_checksum == 1);
    (void)frame_ip(f, hosts_mac, gw_mac, ROUTER, IP4_ALL_HOSTS, IGMP, 4); /* half a message */
    net_input(&nif, f, 14 + 20 + 4);
    KTEST_CHECK(net_next_deadline_ms(&nif) == 0 && nif.stats.drop_malformed == 1);
    net_input(&nif, f, igmp_frame(f, mdns_mac, MDNS, REPORT, MDNS)); /* a neighbour's report */
    net_input(&nif, f, igmp_frame(f, hosts_mac, IP4_ALL_HOSTS, 0xff, 0));
    net_tick(&nif, 60000);
    KTEST_CHECK(cap.n == 0);
}

static void test_a_group_is_no_amplifier_and_no_source(void) {
    uint8_t f[ETH_FRAME_MAX];
    uint8_t *ic;
    joined();
    ic = frame_ip(f, mdns_mac, gw_mac, ROUTER, MDNS, 1, 8); /* an echo request to the group */
    memset(ic, 0, 8);
    ic[0] = 8;
    fp16(ic + 2, net_checksum(ic, 8, 0));
    net_input(&nif, f, 14 + 20 + 8);
    (void)frame_ip(f, mdns_mac, gw_mac, ROUTER, MDNS, 6, 20); /* TCP to the group */
    net_input(&nif, f, 14 + 20 + 20);
    KTEST_CHECK(cap.n == 0 && nif.stats.drop_not_ours == 2);
    net_input(&nif, f, frame_udp(f, mdns_mac, gw_mac, MDNS, MDNS, 5353, 5353, "x", 1)); /* from a group */
    hear(hosts_mac, IP4_ALL_HOSTS); /* all-hosts carries IGMP, not datagrams */
    KTEST_CHECK(got_n == 0 && cap.n == 0 && nif.stats.drop_not_ours == 4);
}

static void test_the_last_leave_says_so(void) {
    joined();
    KTEST_CHECK(net_group_join(&nif, MDNS) == KERR_OK && cap.n == 0); /* a second holder: no report */
    KTEST_CHECK(net_group_leave(&nif, MDNS) == KERR_OK && cap.n == 0 && net_group_joined(&nif, MDNS));
    KTEST_CHECK(net_group_leave(&nif, MDNS) == KERR_OK);
    KTEST_CHECK(cap.n == 1 && sent_igmp(0, routers_mac, LEAVE, MDNS) && !net_group_joined(&nif, MDNS));
    hear(mdns_mac, MDNS);
    KTEST_CHECK(got_n == 0);
    net_tick(&nif, 60000);
    KTEST_CHECK(cap.n == 1 && net_group_leave(&nif, MDNS) == KERR_NOENT);
}

static void test_join_refusals(void) {
    configured();
    KTEST_CHECK(net_group_join(&nif, US) == KERR_INVAL);
    KTEST_CHECK(net_group_join(&nif, IP4_BROADCAST) == KERR_INVAL);
    KTEST_CHECK(net_group_join(&nif, 0) == KERR_INVAL && net_group_leave(&nif, 0) == KERR_NOENT);
    KTEST_CHECK(!net_group_joined(&nif, 0));
    for (uint32_t i = 0; i < NET_GROUPS; i++) {
        KTEST_CHECK(net_group_join(&nif, IP4(239, 0, 0, 1 + i)) == KERR_OK);
    }
    KTEST_CHECK(net_group_join(&nif, IP4(239, 0, 1, 0)) == KERR_NOMEM);
    KTEST_CHECK(net_group_join(&nif, IP4(239, 0, 0, 1)) == KERR_OK); /* a held one still takes holders */
    KTEST_CHECK(net_group_leave(&nif, IP4(239, 0, 0, 2)) == KERR_OK);
    KTEST_CHECK(net_group_join(&nif, IP4(239, 0, 1, 0)) == KERR_OK);
}

static void test_all_hosts_is_joined_silently(void) {
    configured();
    KTEST_CHECK(net_group_join(&nif, IP4_ALL_HOSTS) == KERR_OK && cap.n == 0);
    query(hosts_mac, IP4_ALL_HOSTS, 0);
    net_tick(&nif, 9000);
    KTEST_CHECK(net_group_leave(&nif, IP4_ALL_HOSTS) == KERR_OK && cap.n == 0);
}

static void test_sending_to_a_group_needs_no_arp(void) {
    struct udp_out o = {.dst = MDNS, .sport = 5353, .dport = 5353, .ttl = 255};
    configured();
    KTEST_CHECK(net_udp_send_as(&nif, &o, "hi", 2) == KERR_OK);
    KTEST_CHECK(cap.n == 1 && memcmp(cap.frame[0], mdns_mac, 6) == 0 && cap.frame[0][F_IP + 8] == 255);
    KTEST_CHECK(fg32(cap.frame[0] + F_IP + 12) == US && fg32(cap.frame[0] + F_IP + 16) == MDNS);
    KTEST_CHECK(net_udp_send(&nif, MDNS, 5353, 5353, "hi", 2) == KERR_OK);
    KTEST_CHECK(cap.n == 2 && cap.frame[1][F_IP + 8] == 1); /* a group's usual TTL keeps it on the link */
    KTEST_CHECK(got_n == 0);
}

static void test_a_sender_hears_itself_only_when_it_asks_and_is_a_member(void) {
    struct udp_out o = {.dst = MDNS, .sport = 5353, .dport = 5353, .ttl = 1, .loop = true};
    configured();
    (void)net_udp_send_as(&nif, &o, "hi", 2);
    KTEST_CHECK(got_n == 0); /* not a member */
    joined();
    (void)net_udp_send_as(&nif, &o, "hi", 2);
    KTEST_CHECK(cap.n == 1 && got_n == 1 && got.src == US && got.dst == MDNS && got.len == 2);
    o.loop = false;
    (void)net_udp_send_as(&nif, &o, "hi", 2);
    KTEST_CHECK(cap.n == 2 && got_n == 1);
    o = (struct udp_out){.dst = MDNS, .sport = 5353, .dport = 5353, .ttl = 0, .loop = true};
    (void)net_udp_send_as(&nif, &o, "hi", 2);
    KTEST_CHECK(cap.n == 2 && got_n == 2); /* TTL 0: this host only */
}

static void test_random_igmp_does_not_crash(void) {
    uint8_t f[ETH_FRAME_MAX];
    joined();
    srand(7);
    for (int i = 0; i < 20000; i++) {
        uint32_t plen = (uint32_t)(rand() % 64);
        uint8_t *m = frame_ip(f, rand() % 2 ? hosts_mac : mdns_mac, gw_mac, ROUTER,
                              rand() % 2 ? IP4_ALL_HOSTS : MDNS, IGMP, plen);
        for (uint32_t b = 0; b < plen; b++) {
            m[b] = (uint8_t)rand();
        }
        if (plen >= 8 && rand() % 2) {
            m[0] = QUERY;
            fp16(m + 2, 0);
            fp16(m + 2, net_checksum(m, plen, 0));
        }
        net_input(&nif, f, 14 + 20 + plen);
        net_tick(&nif, 2000 + (uint64_t)i * 7);
    }
    KTEST_CHECK(net_group_joined(&nif, MDNS));
}

int main(void) {
    KTEST_RUN(test_a_group_is_deaf_until_joined);
    KTEST_RUN(test_a_join_announces_and_hears);
    KTEST_RUN(test_the_join_reports_once_more);
    KTEST_RUN(test_another_group_on_the_same_mac_is_not_ours);
    KTEST_RUN(test_a_query_is_answered_from_the_tick);
    KTEST_RUN(test_a_query_for_one_group_asks_that_group);
    KTEST_RUN(test_a_query_flood_is_not_a_report_flood);
    KTEST_RUN(test_hostile_igmp_is_dropped);
    KTEST_RUN(test_a_group_is_no_amplifier_and_no_source);
    KTEST_RUN(test_the_last_leave_says_so);
    KTEST_RUN(test_join_refusals);
    KTEST_RUN(test_all_hosts_is_joined_silently);
    KTEST_RUN(test_sending_to_a_group_needs_no_arp);
    KTEST_RUN(test_a_sender_hears_itself_only_when_it_asks_and_is_a_member);
    KTEST_RUN(test_random_igmp_does_not_crash);
    return ktest_failures();
}
