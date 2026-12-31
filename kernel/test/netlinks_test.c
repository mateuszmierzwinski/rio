/* Two interfaces under one set of sockets (plan K11.1): each hears and
 * answers for its own address on its own device, programs' ports are heard
 * on both, and what a program sends leaves by the interface that reaches
 * the destination, from that interface's address. */
#include "core/net/net.h"
#include "core/net/net_internal.h"

#include <stdio.h>
#include <stdlib.h>

#include "core/errno.h"
#include "ktest.h"
#include "net_frames.h"

static const uint8_t mac_a[6] = {0x02, 0x4d, 0x4b, 0x00, 0x00, 0x01};
static const uint8_t mac_b[6] = {0x02, 0x4d, 0x4b, 0x00, 0x00, 0x02};
static const uint8_t peer_a[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static const uint8_t peer_b[6] = {0x52, 0x55, 0x0b, 0x00, 0x02, 0x02};

#define ADDR_A   IP4(10, 0, 2, 15)
#define GW_A     IP4(10, 0, 2, 2)
#define ADDR_B   IP4(192, 168, 7, 9)
#define HOST_B   IP4(192, 168, 7, 30)
#define FAR_AWAY IP4(8, 8, 8, 8)

static struct capture cap_a, cap_b;
static struct netif first, second;
static struct udp_datagram got;
static struct netif *got_on;
static int got_n;
static char got_data[64];

static void fresh(void) {
    struct netdev_port dev_a = {.send = capture_send, .self = &cap_a};
    struct netdev_port dev_b = {.send = capture_send, .self = &cap_b};
    struct net_events ev = {0};
    memset(&cap_a, 0, sizeof cap_a);
    memset(&cap_b, 0, sizeof cap_b);
    got_n = 0;
    got_on = NULL;
    net_init(&first, mac_a, &dev_a, &ev);
    net_attach(&first, &second, "eth1", mac_b, &dev_b);
    first.ip = ADDR_A, first.mask = IP4(255, 255, 255, 0), first.gateway = GW_A;
    second.ip = ADDR_B, second.mask = IP4(255, 255, 255, 0);
}

/* Each interface is told its neighbour's hardware address by an ARP reply
 * it asked for. */
static void learn(struct netif *nif, struct capture *cap, const uint8_t *our, const uint8_t *their, ip4_t ip) {
    uint8_t f[ETH_FRAME_MAX];
    uint8_t *a = f + 14;
    (void)net_udp_send(nif, ip, 1, 9, "x", 1); /* held: asks by ARP */
    memcpy(f, our, 6);
    memcpy(f + 6, their, 6);
    fp16(f + 12, 0x0806);
    fp16(a, 1), fp16(a + 2, 0x0800), a[4] = 6, a[5] = 4, fp16(a + 6, 2);
    memcpy(a + 8, their, 6);
    fp32(a + 14, ip);
    memcpy(a + 18, our, 6);
    fp32(a + 24, nif->ip);
    net_input(nif, f, 42);
    memset(cap, 0, sizeof *cap);
}

static void neighbours_known(void) {
    fresh();
    learn(&first, &cap_a, mac_a, peer_a, GW_A);
    learn(&second, &cap_b, mac_b, peer_b, HOST_B);
}

static void on_datagram(void *self, struct netif *nif, const struct udp_datagram *d) {
    (void)self;
    got = *d;
    got_on = nif;
    got_n++;
    memcpy(got_data, d->data, d->len < sizeof got_data ? d->len : sizeof got_data);
}

static const struct udp_handler listener = {.receive = on_datagram};

static void test_the_second_interface_has_its_name_and_its_stack(void) {
    fresh();
    KTEST_CHECK(strcmp(first.name, "eth0") == 0 && strcmp(second.name, "eth1") == 0);
    KTEST_CHECK(first.stack == &first && second.stack == &first && first.link_next == &second);
    KTEST_CHECK(net_has_address(&first) && net_has_address(&second));
    KTEST_CHECK(net_link_owning(&first, ADDR_B) == &second && net_link_owning(&second, ADDR_A) == &first);
    KTEST_CHECK(net_link_owning(&first, FAR_AWAY) == NULL && net_link_owning(&first, 0) == NULL);
    KTEST_CHECK(net_is_local(&first, ADDR_B) && net_is_local(&second, ADDR_A) && !net_is_local(&first, HOST_B));
}

static void test_no_address_anywhere_is_said(void) {
    fresh();
    first.ip = second.ip = 0;
    KTEST_CHECK(!net_has_address(&first) && !net_has_address(&second));
    second.ip = ADDR_B;
    KTEST_CHECK(net_has_address(&first));
}

static void test_a_port_bound_once_is_heard_on_both(void) {
    uint8_t f[ETH_FRAME_MAX];
    neighbours_known();
    KTEST_CHECK(net_udp_bind(&first, 5000, &listener) == KERR_OK);
    KTEST_CHECK(net_udp_bind(&second, 5000, &listener) == KERR_EXIST); /* one table */
    net_input(&first, f, frame_udp(f, mac_a, peer_a, GW_A, ADDR_A, 7000, 5000, "one", 3));
    KTEST_CHECK(got_n == 1 && got_on == &first && got.dst == ADDR_A && memcmp(got_data, "one", 3) == 0);
    net_input(&second, f, frame_udp(f, mac_b, peer_b, HOST_B, ADDR_B, 7000, 5000, "two", 3));
    KTEST_CHECK(got_n == 2 && got_on == &second && got.dst == ADDR_B && memcmp(got_data, "two", 3) == 0);
}

static void test_an_interface_refuses_the_other_ones_address(void) {
    uint8_t f[ETH_FRAME_MAX];
    neighbours_known();
    KTEST_CHECK(net_udp_bind(&first, 5000, &listener) == KERR_OK);
    net_input(&second, f, frame_udp(f, mac_b, peer_b, HOST_B, ADDR_A, 7000, 5000, "no", 2));
    KTEST_CHECK(got_n == 0 && second.stats.drop_not_ours == 1);
}

static void test_a_datagram_leaves_by_the_interface_that_reaches_it(void) {
    neighbours_known();
    KTEST_CHECK(net_udp_send(&first, HOST_B, 4000, 9, "to-b", 4) == KERR_OK);
    KTEST_CHECK(cap_a.n == 0 && cap_b.n == 1);
    KTEST_CHECK(memcmp(cap_b.frame[0], peer_b, 6) == 0 && memcmp(cap_b.frame[0] + 6, mac_b, 6) == 0);
    KTEST_CHECK(fg32(cap_b.frame[0] + F_IP + 12) == ADDR_B && fg32(cap_b.frame[0] + F_IP + 16) == HOST_B);
    KTEST_CHECK(memcmp(cap_b.frame[0] + F_DATA, "to-b", 4) == 0);
    /* the checksum was made over the address it really left from */
    KTEST_CHECK(fg16(cap_b.frame[0] + F_UDP + 6) != 0);
    KTEST_CHECK(net_udp_send(&first, FAR_AWAY, 4000, 9, "far", 3) == KERR_OK);
    KTEST_CHECK(cap_a.n == 1 && cap_b.n == 1 && memcmp(cap_a.frame[0], peer_a, 6) == 0);
    KTEST_CHECK(fg32(cap_a.frame[0] + F_IP + 12) == ADDR_A);
}

static void test_the_source_named_chooses_the_interface(void) {
    neighbours_known();
    /* an answer from the second interface's address to a host only the
     * first one's gateway reaches still leaves by the second: it is held
     * there for its neighbour, and the first sends nothing */
    KTEST_CHECK(net_udp_send_from(&first, ADDR_B, HOST_B, 4000, 9, "from-b", 6) == KERR_OK);
    KTEST_CHECK(cap_b.n == 1 && cap_a.n == 0 && fg32(cap_b.frame[0] + F_IP + 12) == ADDR_B);
    KTEST_CHECK(net_way_out(&first, ADDR_B, FAR_AWAY) == &second);
    KTEST_CHECK(net_way_out(&second, ADDR_A, HOST_B) == &first);
}

static void test_way_out_rules(void) {
    fresh();
    KTEST_CHECK(net_way_out(&first, 0, HOST_B) == &second);
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &first);          /* the one with a gateway */
    KTEST_CHECK(net_way_out(&second, 0, FAR_AWAY) == &first);         /* the second has none */
    KTEST_CHECK(net_way_out(&second, 0, IP4_BROADCAST) == &second);   /* stays where asked */
    KTEST_CHECK(net_way_out(&second, 0, IP4(224, 0, 0, 251)) == &second);
    KTEST_CHECK(net_way_out(&second, 0, IP4(127, 0, 0, 1)) == &second);
    second.gateway = IP4(192, 168, 7, 1);
    KTEST_CHECK(net_way_out(&second, 0, FAR_AWAY) == &second);        /* a tie: the one asked */
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &first);
    first.ip = 0;                                                     /* the first lost its address */
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &second);
    KTEST_CHECK(net_source_for(&first, FAR_AWAY) == ADDR_B);
    first.ip = ADDR_A;
    KTEST_CHECK(net_route_add(&second, IP4(8, 8, 0, 0), IP4(255, 255, 0, 0), IP4(192, 168, 7, 1)) == KERR_OK);
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &second);         /* a route that names it */
}

static uint32_t ping_to(uint8_t *f, const uint8_t *dst_mac, const uint8_t *src_mac, ip4_t src, ip4_t dst) {
    uint8_t *ic = frame_ip(f, dst_mac, src_mac, src, dst, 1, 16);
    memset(ic, 0, 16);
    ic[0] = 8;
    fp16(ic + 4, 77), fp16(ic + 6, 3);
    fp16(ic + 2, net_checksum(ic, 16, 0));
    return 14 + 20 + 16;
}

static void test_each_interface_answers_a_ping_itself(void) {
    uint8_t f[ETH_FRAME_MAX];
    neighbours_known();
    net_input(&second, f, ping_to(f, mac_b, peer_b, HOST_B, ADDR_B));
    KTEST_CHECK(cap_b.n == 1 && cap_a.n == 0 && cap_b.frame[0][F_L4] == 0);
    KTEST_CHECK(fg32(cap_b.frame[0] + F_IP + 12) == ADDR_B && fg32(cap_b.frame[0] + F_IP + 16) == HOST_B);
    net_input(&first, f, ping_to(f, mac_a, peer_a, GW_A, ADDR_A));
    KTEST_CHECK(cap_a.n == 1 && cap_b.n == 1 && fg32(cap_a.frame[0] + F_IP + 12) == ADDR_A);
}

static void test_the_other_interfaces_own_address_is_local(void) {
    neighbours_known();
    KTEST_CHECK(net_udp_bind(&first, 5000, &listener) == KERR_OK);
    KTEST_CHECK(net_udp_send(&first, ADDR_B, 4000, 5000, "home", 4) == KERR_OK);
    KTEST_CHECK(got_n == 1 && got.dst == ADDR_B && memcmp(got_data, "home", 4) == 0);
    KTEST_CHECK(cap_a.n == 0 && cap_b.n == 0); /* never on a wire */
}

static void test_each_interface_keeps_its_own_clock_and_neighbours(void) {
    neighbours_known();
    net_tick(&first, 500);
    net_tick(&second, 700);
    KTEST_CHECK(first.now_ms == 500 && second.now_ms == 700);
    /* the first's neighbour is not known to the second: a datagram for the
     * second's network to an unknown host asks there, not on the first */
    KTEST_CHECK(net_udp_send(&first, IP4(192, 168, 7, 31), 4000, 9, "who", 3) == KERR_AGAIN);
    KTEST_CHECK(cap_b.n == 1 && cap_a.n == 0 && fg16(cap_b.frame[0] + 12) == 0x0806);
}

/* Two interfaces on the same network (a wire and Wi-Fi in one house): the
 * lower metric is the way out, and one whose link is gone is no way at all. */
static void test_the_lower_metric_wins_between_equals(void) {
    fresh();
    second.ip = IP4(10, 0, 2, 16), second.gateway = GW_A;
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &first); /* equal: the one asked */
    first.metric = 600, second.metric = 100;
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &second);
    KTEST_CHECK(net_way_out(&first, 0, GW_A) == &second);
    KTEST_CHECK(ipv4_source_for(&first, FAR_AWAY) == IP4(10, 0, 2, 16));
    KTEST_CHECK(net_way_out(&first, ADDR_A, FAR_AWAY) == &first); /* an answer still goes back its way */
    first.metric = 100, second.metric = 101;
    KTEST_CHECK(net_way_out(&second, 0, FAR_AWAY) == &first);
}

static void test_a_more_specific_route_beats_a_better_metric(void) {
    fresh();
    first.metric = 100, second.metric = 600;
    KTEST_CHECK(net_way_out(&first, 0, HOST_B) == &second);
}

static void test_nothing_leaves_by_an_interface_without_a_link(void) {
    fresh();
    second.ip = IP4(10, 0, 2, 16), second.gateway = GW_A;
    first.metric = 100, second.metric = 600;
    first.no_carrier = true;
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &second);
    KTEST_CHECK(ipv4_source_for(&first, FAR_AWAY) == IP4(10, 0, 2, 16));
    first.no_carrier = false;
    KTEST_CHECK(net_way_out(&first, 0, FAR_AWAY) == &first);
}

int main(void) {
    KTEST_RUN(test_the_second_interface_has_its_name_and_its_stack);
    KTEST_RUN(test_the_lower_metric_wins_between_equals);
    KTEST_RUN(test_a_more_specific_route_beats_a_better_metric);
    KTEST_RUN(test_nothing_leaves_by_an_interface_without_a_link);
    KTEST_RUN(test_no_address_anywhere_is_said);
    KTEST_RUN(test_a_port_bound_once_is_heard_on_both);
    KTEST_RUN(test_an_interface_refuses_the_other_ones_address);
    KTEST_RUN(test_a_datagram_leaves_by_the_interface_that_reaches_it);
    KTEST_RUN(test_the_source_named_chooses_the_interface);
    KTEST_RUN(test_way_out_rules);
    KTEST_RUN(test_each_interface_answers_a_ping_itself);
    KTEST_RUN(test_the_other_interfaces_own_address_is_local);
    KTEST_RUN(test_each_interface_keeps_its_own_clock_and_neighbours);
    return ktest_failures();
}
