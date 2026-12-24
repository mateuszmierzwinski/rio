/* How the computer gets its address (netconf.h): addresses, faults, the
 * file, the computer's name; with what a person might type and worse. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "netconf.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static void test_addresses(void) {
    uint32_t a = 0;
    CHECK(netconf_ipv4("192.168.86.20", &a) && a == 0xc0a85614u);
    CHECK(netconf_ipv4("0.0.0.0", &a) && a == 0 && netconf_ipv4("255.255.255.255", &a) && a == 0xffffffffu);
    a = 7;
    CHECK(!netconf_ipv4("", &a) && !netconf_ipv4("192.168.86", &a) && !netconf_ipv4("192.168.86.20.1", &a));
    CHECK(!netconf_ipv4("192.168.86.256", &a) && !netconf_ipv4("192.168..20", &a) && !netconf_ipv4(".192.168.86.20", &a));
    CHECK(!netconf_ipv4("192.168.86.20 ", &a) && !netconf_ipv4("192.168.86.2o", &a) && !netconf_ipv4("1.2.3.4.", &a));
    CHECK(!netconf_ipv4("0192.168.86.20", &a) && !netconf_ipv4("-1.2.3.4", &a) && !netconf_ipv4("99999999999.1.1.1", &a));
    CHECK(a == 7); /* a refusal writes nothing */
}

static struct netconf good(void) {
    struct netconf c = {.manual = true};
    strcpy(c.address, "192.168.86.20"), strcpy(c.netmask, "255.255.255.0");
    strcpy(c.gateway, "192.168.86.1"), strcpy(c.dns, "192.168.86.1");
    return c;
}

static void test_faults(void) {
    struct netconf c = good();
    CHECK(netconf_fault(&c) == NULL);
    strcpy(c.netmask, "255.0.255.0"); /* ones not all at the front */
    CHECK(netconf_fault(&c) != NULL);
    strcpy(c.netmask, "0.0.0.0");
    CHECK(netconf_fault(&c) != NULL);
    strcpy(c.netmask, "255.255.255.255");
    CHECK(netconf_fault(&c) != NULL);
    c = good(), strcpy(c.address, "192.168.86.0"); /* the network's own */
    CHECK(netconf_fault(&c) != NULL);
    c = good(), strcpy(c.address, "192.168.86.255"); /* its broadcast */
    CHECK(netconf_fault(&c) != NULL);
    c = good(), strcpy(c.gateway, "192.168.87.1"); /* on another network */
    CHECK(netconf_fault(&c) != NULL);
    c = good(), strcpy(c.gateway, "192.168.86.20"); /* itself */
    CHECK(netconf_fault(&c) != NULL);
    c = good(), strcpy(c.dns, "dns.example");
    CHECK(netconf_fault(&c) != NULL);
    c = good(), strcpy(c.dns, "8.8.8.8"); /* a DNS server may be anywhere */
    CHECK(netconf_fault(&c) == NULL);
    c = good(), strcpy(c.address, "");
    CHECK(netconf_fault(&c) != NULL);
}

/* The settings in a string, all of it and no more. */
static struct netconf parse(const char *text) {
    return netconf_parse(text, strlen(text));
}

static void test_the_file(void) {
    struct netconf c = good(), back;
    char out[NETCONF_BYTES];
    size_t n = netconf_format(&c, out);
    CHECK(n == strlen(out) && strstr(out, "mode=manual\n") == out && strstr(out, "gateway=192.168.86.1\n") != NULL);
    back = netconf_parse(out, n);
    CHECK(back.manual && strcmp(back.address, "192.168.86.20") == 0 && strcmp(back.dns, "192.168.86.1") == 0);
    back = parse("mode=manual\naddress=192.168.86.20\n"); /* manual with fields missing: not a setting */
    CHECK(!back.manual);
    back = parse("mode=manual\naddress=192.168.86.20\nnetmask=255.255.255.0\ngateway=10.0.0.1\ndns=1.1.1.1\n");
    CHECK(!back.manual); /* the gateway is elsewhere */
    back = parse("");
    CHECK(!back.manual && back.address[0] == '\0');
    back = parse("address=an address far longer than an address may be\nmode=dhcp\n");
    CHECK(!back.manual && back.address[0] == '\0'); /* too long: refused whole, not cut */
    c = good(), c.manual = false;
    CHECK(netconf_format(&c, out) > 0 && strstr(out, "mode=dhcp\n") == out);
}

static void test_names(void) {
    CHECK(netconf_name_ok("binnacle") && netconf_name_ok("rio-1") && netconf_name_ok("A"));
    CHECK(!netconf_name_ok("") && !netconf_name_ok("-rio") && !netconf_name_ok("rio-") && !netconf_name_ok("my computer"));
    CHECK(!netconf_name_ok("rio.local") && !netconf_name_ok("rio\n") && !netconf_name_ok("r\xc3\xb3"));
    CHECK(!netconf_name_ok("a234567890123456789012345678901234567890123456789012345678901234")); /* 64 */
    CHECK(netconf_name_ok("a23456789012345678901234567890123456789012345678901234567890123"));   /* 63 */
}

static void test_typed(void) {
    struct netconf c;
    CHECK(netconf_typed("192.168.86.20", "255.255.255.0", "192.168.86.1", "1.1.1.1", &c) == NULL);
    CHECK(c.manual && strcmp(c.gateway, "192.168.86.1") == 0 && strcmp(c.dns, "1.1.1.1") == 0);
    CHECK(netconf_typed("192.168.86.20", "255.255.255.0", "192.168.86.1", "", &c) != NULL && !c.manual && c.address[0] == '\0');
    /* cut to an address's length this would be one (192.168.186.123): it is refused, not cut */
    CHECK(netconf_typed("192.168.186.1234", "255.255.255.0", "192.168.186.1", "1.1.1.1", &c) != NULL);
    CHECK(netconf_typed("", "", "", "", &c) != NULL && netconf_typed("a", "b", "c", "d", &c) != NULL);
}

static void test_what_is_in_force(void) {
    char out[NETCONF_ADDRESS] = "untouched";
    const char *routes = "Kernel IP routing table\n"
                         "Destination     Gateway         Genmask         Flags Metric Ref    Use Iface\n"
                         "192.168.86.0    0.0.0.0         255.255.255.0   U     0      0        0 eth0\n"
                         "0.0.0.0         192.168.86.1    0.0.0.0         UG    0      0        0 eth0\n";
    CHECK(netconf_gateway(routes, out) && strcmp(out, "192.168.86.1") == 0);
    strcpy(out, "untouched");
    CHECK(!netconf_gateway("", out) && !netconf_gateway("Kernel IP routing table\n", out));
    CHECK(!netconf_gateway("0.0.0.0 somewhere 0.0.0.0\n", out) && !netconf_gateway("0.0.0.0\n", out));
    CHECK(!netconf_gateway("0.0.0.0   192.168.86.1234567890123 0.0.0.0\n", out) && !netconf_gateway("10.0.0.0.0 1.2.3.4\n", out));
    CHECK(!netconf_gateway("default         192.168.86.1    0.0.0.0\n", out)); /* route without -n: not this table */
    CHECK(strcmp(out, "untouched") == 0);
    CHECK(netconf_gateway("0.0.0.0\t10.0.0.1", out) && strcmp(out, "10.0.0.1") == 0); /* no newline at the end */
    CHECK(netconf_nameserver("# made by hand\nsearch lan\nnameserver 192.168.86.1\nnameserver 8.8.8.8\n", out));
    CHECK(strcmp(out, "192.168.86.1") == 0);
    CHECK(netconf_nameserver("nameserver not-one\nnameserver   9.9.9.9", out) && strcmp(out, "9.9.9.9") == 0);
    CHECK(!netconf_nameserver("", out) && !netconf_nameserver("nameservers 1.1.1.1\n", out) && !netconf_nameserver("nameserver\n", out));
}

int main(void) {
    test_typed();
    test_what_is_in_force();
    test_addresses();
    test_faults();
    test_the_file();
    test_names();
    srand(13);
    for (int round = 0; round < 20000; round++) { /* junk in: no crash, never a manual setting with a fault */
        char junk[300];
        size_t n = (size_t)(rand() % (int)sizeof junk);
        struct netconf c;
        for (size_t i = 0; i < n; i++) junk[i] = (char)("mode=manualdrsgtwyk0123456789. \t\n\x00\xff"[rand() % 36]);
        char *exact = malloc(n == 0 ? 1 : n);
        memcpy(exact, junk, n);
        c = netconf_parse(exact, n);
        free(exact);
        CHECK(!c.manual || netconf_fault(&c) == NULL);
        CHECK(memchr(c.address, '\0', sizeof c.address) != NULL && memchr(c.dns, '\0', sizeof c.dns) != NULL);
        junk[n == 0 ? 0 : n - 1u] = '\0'; /* and as a table or a resolv.conf: no crash, only addresses out */
        char found[NETCONF_ADDRESS] = "";
        uint32_t value;
        CHECK(!netconf_gateway(junk, found) || netconf_ipv4(found, &value));
        CHECK(!netconf_nameserver(junk, found) || netconf_ipv4(found, &value));
    }
    return failures != 0;
}
