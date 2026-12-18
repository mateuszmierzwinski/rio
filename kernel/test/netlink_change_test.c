/* The route family's write requests against a plain netif: what ifconfig
 * and route send, and the hostile shapes of the same messages (lengths that
 * lie, attributes past the end, other families, tables and interfaces). */
#include "kernel/netlink_change.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static struct netif nif;
static uint8_t msg[256] __attribute__((aligned(4)));

/* A host on 192.168.86.10/24 with gateway .1, DHCP bound. */
static void fresh(void) {
    memset(&nif, 0, sizeof nif);
    nif.ip = IP4(192, 168, 86, 10);
    nif.mask = IP4(255, 255, 255, 0);
    nif.gateway = IP4(192, 168, 86, 1);
    nif.dhcp.state = DHCP_BOUND;
}

/* Starts a message of type with flags and a fixed part of n bytes. */
static void *begin(uint16_t type, uint16_t flags, uint32_t n) {
    struct nlmsghdr *h = (struct nlmsghdr *)msg;
    memset(msg, 0, sizeof msg);
    h->nlmsg_len = NLMSG_HDRLEN + NLMSG_ALIGN(n);
    h->nlmsg_type = type;
    h->nlmsg_flags = (uint16_t)(NLM_F_REQUEST | flags);
    return msg + NLMSG_HDRLEN;
}

/* Appends an attribute with a 4-byte IPv4 address (or any 4 bytes). */
static void attr4(uint16_t type, uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    struct nlmsghdr *h = (struct nlmsghdr *)msg;
    uint8_t *p = msg + h->nlmsg_len;
    struct rtattr ra = {.rta_len = (uint16_t)RTA_LENGTH(4u), .rta_type = type};
    memcpy(p, &ra, sizeof ra);
    p[4] = a, p[5] = b, p[6] = c, p[7] = d;
    h->nlmsg_len += RTA_ALIGN(RTA_LENGTH(4u));
}

static int32_t send_it(void) {
    return netlink_change(&nif, (const struct nlmsghdr *)msg);
}

/* ifconfig eth0 10.1.2.3 netmask 255.255.0.0 */
static int32_t set_addr(uint16_t type, uint8_t family, uint8_t prefix, uint32_t index) {
    struct ifaddrmsg *m = begin(type, NLM_F_ACK, sizeof *m);
    m->ifa_family = family;
    m->ifa_prefixlen = prefix;
    m->ifa_index = index;
    attr4(IFA_LOCAL, 10, 1, 2, 3);
    return send_it();
}

/* A route message; gateway and dst attributes are added by the caller. */
static struct rtmsg *route(uint16_t type, uint16_t flags, uint8_t dst_len) {
    struct rtmsg *m = begin(type, flags, sizeof *m);
    m->rtm_family = NL_FAMILY_INET;
    m->rtm_dst_len = dst_len;
    m->rtm_table = RT_TABLE_MAIN;
    m->rtm_type = RTN_UNICAST;
    return m;
}

static void test_an_address_is_set_and_taken_away(void) {
    fresh();
    KTEST_CHECK(set_addr(RTM_NEWADDR, NL_FAMILY_INET, 16, NL_ETH_INDEX) == KERR_OK);
    KTEST_CHECK(nif.ip == IP4(10, 1, 2, 3) && nif.mask == IP4(255, 255, 0, 0) && nif.dhcp.state == DHCP_OFF);
    KTEST_CHECK(nif.gateway == 0u); /* 192.168.86.1 is off the new subnet */
    KTEST_CHECK(set_addr(RTM_DELADDR, NL_FAMILY_INET, 16, NL_ETH_INDEX) == KERR_OK && nif.ip == 0u);
    KTEST_CHECK(set_addr(RTM_DELADDR, NL_FAMILY_INET, 16, NL_ETH_INDEX) == -99); /* EADDRNOTAVAIL */
}

static void test_address_requests_it_cannot_do_are_refused(void) {
    fresh();
    KTEST_CHECK(set_addr(RTM_NEWADDR, 10, 64, NL_ETH_INDEX) == KERR_NOTSUP); /* AF_INET6 */
    KTEST_CHECK(set_addr(RTM_NEWADDR, NL_FAMILY_INET, 8, NL_LO_INDEX) == KERR_NOTSUP);
    KTEST_CHECK(set_addr(RTM_NEWADDR, NL_FAMILY_INET, 24, 7) == KERR_NODEV);
    KTEST_CHECK(set_addr(RTM_NEWADDR, NL_FAMILY_INET, 0, NL_ETH_INDEX) == KERR_INVAL);
    KTEST_CHECK(set_addr(RTM_NEWADDR, NL_FAMILY_INET, 33, NL_ETH_INDEX) == KERR_INVAL);
    (void)begin(RTM_NEWADDR, 0, sizeof(struct ifaddrmsg)); /* no address at all */
    ((struct ifaddrmsg *)(msg + NLMSG_HDRLEN))->ifa_family = NL_FAMILY_INET;
    ((struct ifaddrmsg *)(msg + NLMSG_HDRLEN))->ifa_prefixlen = 24;
    ((struct ifaddrmsg *)(msg + NLMSG_HDRLEN))->ifa_index = NL_ETH_INDEX;
    KTEST_CHECK(send_it() == KERR_INVAL);
    KTEST_CHECK(nif.ip == IP4(192, 168, 86, 10) && nif.dhcp.state == DHCP_BOUND); /* nothing changed */
}

static void test_the_default_route_is_the_gateway(void) {
    fresh();
    (void)route(RTM_NEWROUTE, NLM_F_CREATE | NLM_F_EXCL, 0);
    attr4(RTA_GATEWAY, 192, 168, 86, 254);
    KTEST_CHECK(send_it() == KERR_EXIST); /* there is one, and EXCL says do not replace it */
    (void)route(RTM_NEWROUTE, NLM_F_CREATE | NLM_F_REPLACE, 0);
    attr4(RTA_GATEWAY, 192, 168, 86, 254);
    KTEST_CHECK(send_it() == KERR_OK && nif.gateway == IP4(192, 168, 86, 254));
    (void)route(RTM_DELROUTE, 0, 0);
    attr4(RTA_GATEWAY, 192, 168, 86, 1);
    KTEST_CHECK(send_it() == KERR_SRCH); /* not the gateway there is */
    (void)route(RTM_DELROUTE, 0, 0);
    KTEST_CHECK(send_it() == KERR_OK && nif.gateway == 0u);
    KTEST_CHECK(send_it() == KERR_SRCH);
    (void)route(RTM_NEWROUTE, NLM_F_CREATE, 0);
    attr4(RTA_GATEWAY, 10, 0, 0, 1);
    KTEST_CHECK(send_it() == KERR_NETUNREACH);
    (void)route(RTM_NEWROUTE, NLM_F_CREATE, 0); /* a default with no gateway */
    KTEST_CHECK(send_it() == KERR_NOTSUP);
}

static void test_a_prefix_route_is_added_and_removed(void) {
    fresh();
    (void)route(RTM_NEWROUTE, NLM_F_CREATE | NLM_F_EXCL, 16);
    attr4(RTA_DST, 10, 9, 0, 0);
    attr4(RTA_GATEWAY, 192, 168, 86, 9);
    attr4(RTA_OIF, NL_ETH_INDEX, 0, 0, 0);
    KTEST_CHECK(send_it() == KERR_OK);
    KTEST_CHECK(net_route_at(&nif, 0) != NULL && net_route_at(&nif, 0)->dst == IP4(10, 9, 0, 0));
    KTEST_CHECK(send_it() == KERR_EXIST);
    (void)route(RTM_DELROUTE, 0, 16);
    attr4(RTA_DST, 10, 9, 0, 0);
    KTEST_CHECK(send_it() == KERR_OK && net_route_at(&nif, 0) == NULL);
    KTEST_CHECK(send_it() == KERR_SRCH);
    (void)route(RTM_NEWROUTE, NLM_F_CREATE, 16); /* a gateway nothing reaches */
    attr4(RTA_DST, 10, 9, 0, 0);
    attr4(RTA_GATEWAY, 172, 16, 0, 1);
    KTEST_CHECK(send_it() == KERR_NETUNREACH);
}

static void test_routes_it_cannot_express_are_refused(void) {
    struct rtmsg *m;
    fresh();
    m = route(RTM_NEWROUTE, NLM_F_CREATE, 16);
    m->rtm_family = 10;
    KTEST_CHECK(send_it() == KERR_NOTSUP);
    m = route(RTM_NEWROUTE, NLM_F_CREATE, 16);
    m->rtm_table = 100;
    KTEST_CHECK(send_it() == KERR_NOTSUP);
    m = route(RTM_NEWROUTE, NLM_F_CREATE, 16);
    m->rtm_type = 6; /* RTN_PROHIBIT */
    KTEST_CHECK(send_it() == KERR_NOTSUP);
    m = route(RTM_NEWROUTE, NLM_F_CREATE, 16);
    m->rtm_src_len = 8;
    KTEST_CHECK(send_it() == KERR_NOTSUP);
    (void)route(RTM_NEWROUTE, NLM_F_CREATE, 33);
    KTEST_CHECK(send_it() == KERR_INVAL);
    (void)route(RTM_NEWROUTE, NLM_F_CREATE, 16); /* no destination */
    KTEST_CHECK(send_it() == KERR_INVAL);
    (void)route(RTM_NEWROUTE, NLM_F_CREATE, 16);
    attr4(RTA_DST, 10, 9, 0, 0);
    attr4(RTA_OIF, NL_LO_INDEX, 0, 0, 0);
    KTEST_CHECK(send_it() == KERR_NOTSUP);
}

/* Lengths that lie: a header shorter than its fixed part, an attribute
 * longer than the message, one of length 0 (which would never advance),
 * and an address of the wrong size. None may be read past or looped on. */
static void test_hostile_lengths(void) {
    struct nlmsghdr *h = (struct nlmsghdr *)msg;
    fresh();
    (void)begin(RTM_NEWADDR, 0, sizeof(struct ifaddrmsg));
    h->nlmsg_len = NLMSG_HDRLEN + 4u;
    KTEST_CHECK(send_it() == KERR_INVAL);
    (void)set_addr(RTM_NEWADDR, NL_FAMILY_INET, 24, 999); /* builds the message */
    ((struct ifaddrmsg *)(msg + NLMSG_HDRLEN))->ifa_index = NL_ETH_INDEX;
    msg[NLMSG_HDRLEN + 8u] = 200; /* rta_len past the end */
    KTEST_CHECK(send_it() == KERR_INVAL);
    msg[NLMSG_HDRLEN + 8u] = 0; /* rta_len 0 */
    KTEST_CHECK(send_it() == KERR_INVAL);
    msg[NLMSG_HDRLEN + 8u] = 6; /* a 2-byte address */
    KTEST_CHECK(send_it() == KERR_INVAL);
    h->nlmsg_len = 3;
    KTEST_CHECK(send_it() == KERR_INVAL);
    KTEST_CHECK(netlink_change(NULL, h) == KERR_INVAL && netlink_change(&nif, NULL) == KERR_INVAL);
    KTEST_CHECK(nif.ip == IP4(192, 168, 86, 10));
}

static void test_only_changes_are_changes(void) {
    KTEST_CHECK(netlink_is_change(RTM_NEWADDR) && netlink_is_change(RTM_DELROUTE));
    KTEST_CHECK(!netlink_is_change(RTM_GETADDR) && !netlink_is_change(RTM_NEWLINK));
    (void)begin(RTM_GETLINK, 0, 0);
    KTEST_CHECK(send_it() == KERR_NOTSUP);
}

int main(void) {
    KTEST_RUN(test_an_address_is_set_and_taken_away);
    KTEST_RUN(test_address_requests_it_cannot_do_are_refused);
    KTEST_RUN(test_the_default_route_is_the_gateway);
    KTEST_RUN(test_a_prefix_route_is_added_and_removed);
    KTEST_RUN(test_routes_it_cannot_express_are_refused);
    KTEST_RUN(test_hostile_lengths);
    KTEST_RUN(test_only_changes_are_changes);
    return ktest_failures();
}
