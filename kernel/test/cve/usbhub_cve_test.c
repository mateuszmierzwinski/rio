/* Hub descriptors from an attacker's side (plan E4.5). A hub is a device
 * like any other: Linux's CVE-2015-5257-class and CVE-2023-37453-class bugs
 * trusted a hub's or device's descriptor lengths and port counts. Here: a
 * descriptor shorter than its fields, one whose bLength runs past the bytes
 * read, zero ports, and 255 ports (which a route nibble cannot name) are
 * refused or cut; every byte string of a random sample stays inside bounds. */
#include "core/usbhub.h"

#include <stdlib.h>
#include <string.h>

#include "ktest.h"

static bool parse_exact(const uint8_t *bytes, uint32_t len, struct usbhub_descriptor *d) {
    uint8_t *copy = malloc(len == 0u ? 1u : len); /* exactly len: ASan catches a read past */
    bool ok;
    memcpy(copy, bytes, len);
    ok = usbhub_parse(copy, len, d);
    free(copy);
    return ok;
}

static void test_short_and_lying_descriptors(void) {
    const uint8_t good[9] = {9, 0x29, 4, 0, 0, 50, 0, 0, 0xff};
    uint8_t lying[9];
    struct usbhub_descriptor d;
    for (uint32_t len = 0; len < 7u; len++) {
        KTEST_CHECK(!parse_exact(good, len, &d));
    }
    memcpy(lying, good, sizeof lying);
    lying[0] = 200;
    KTEST_CHECK(!parse_exact(lying, sizeof lying, &d));
    lying[0] = 9, lying[1] = 0x2b; /* neither a hub's type nor a SuperSpeed hub's */
    KTEST_CHECK(!parse_exact(lying, sizeof lying, &d));
    lying[1] = 0x2a; /* a SuperSpeed hub's: taken, and its think-time bits not believed */
    KTEST_CHECK(parse_exact(lying, sizeof lying, &d) && d.super && d.think_time == 0u);
    lying[0] = 200; /* and its length is checked like the other's */
    KTEST_CHECK(!parse_exact(lying, sizeof lying, &d));
}

static void test_port_counts(void) {
    uint8_t many[9] = {9, 0x29, 255, 0, 0, 50, 0, 0, 0};
    uint8_t none[9] = {9, 0x29, 0, 0, 0, 50, 0, 0, 0};
    struct usbhub_descriptor d;
    KTEST_CHECK(parse_exact(many, sizeof many, &d) && d.ports == USBHUB_PORTS_MAX);
    KTEST_CHECK(!parse_exact(none, sizeof none, &d));
}

static void test_random_descriptors(void) {
    uint8_t b[16];
    struct usbhub_descriptor d;
    srand(1729);
    for (uint32_t round = 0; round < 200000u; round++) {
        uint32_t len = (uint32_t)rand() % sizeof b;
        for (uint32_t i = 0; i < len; i++) {
            b[i] = (uint8_t)rand();
        }
        if (len > 1u && round % 2u == 0u) {
            b[1] = 0x29;
        }
        if (parse_exact(b, len, &d)) {
            KTEST_CHECK(d.ports >= 1u && d.ports <= USBHUB_PORTS_MAX && d.think_time <= 3u);
            KTEST_CHECK(d.power_on_ms <= 510u);
        }
    }
}

/* Every port a hub could claim: a route is made only for 1-15, and never
 * spills out of its tier's nibble. */
static void test_routes_stay_in_their_nibble(void) {
    for (uint32_t tier = 0; tier < 7u; tier++) {
        for (uint32_t port = 0; port < 300u; port++) {
            uint32_t route = 0xdeadu;
            bool ok = usbhub_route(0x11111u, tier, port, &route);
            KTEST_CHECK(ok == (port >= 1u && port <= 15u && tier < USBHUB_TIERS_MAX));
            KTEST_CHECK(!ok || (route >> 20) == 0u);
        }
    }
}

int main(void) {
    KTEST_RUN(test_short_and_lying_descriptors);
    KTEST_RUN(test_port_counts);
    KTEST_RUN(test_random_descriptors);
    KTEST_RUN(test_routes_stay_in_their_nibble);
    return ktest_failures();
}
