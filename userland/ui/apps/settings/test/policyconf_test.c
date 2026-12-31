/* The Internet Sharing and Firewall views' files (policyconf.h), with what
 * System Settings writes and what somebody else might. */
#include <stdio.h>
#include <string.h>

#include "policyconf.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static void test_names(void) {
    char title[32];
    CHECK(policy_name_ok("eth0") && policy_name_ok("wlan0") && policy_name_ok("a"));
    CHECK(!policy_name_ok("") && !policy_name_ok("eth0;reboot") && !policy_name_ok("Eth0") && !policy_name_ok("longname"));
    CHECK(!policy_name_ok("a b") && !policy_name_ok("$(x)"));
    policy_link_title("eth1", title, sizeof title);
    CHECK(strcmp(title, "Ethernet (eth1)") == 0);
    policy_link_title("wlan0", title, sizeof title);
    CHECK(strcmp(title, "Wi-Fi (wlan0)") == 0);
}

static void test_sharing_settings(void) {
    static const char text[] = "sharing=on\ninput=wlan0\noutputs=eth1,eth0\n";
    struct sharingconf c = sharingconf_parse(text, strlen(text));
    char out[POLICY_BYTES];
    CHECK(c.on && strcmp(c.input, "wlan0") == 0 && c.outputs == 2 && sharingconf_shares_to(&c, "eth0"));
    CHECK(sharingconf_format(&c, out) == strlen(text) && strcmp(out, text) == 0);
    CHECK(sharingconf_fault(&c) == NULL);
    CHECK(sharingconf_set_output(&c, "eth0", false) && c.outputs == 1 && !sharingconf_shares_to(&c, "eth0"));
    CHECK(sharingconf_set_output(&c, "eth1", true) && c.outputs == 1); /* once only */
    CHECK(!sharingconf_set_output(&c, "bad name", true) && c.outputs == 1);
}

static void test_sharing_settings_somebody_else_wrote(void) {
    static const char text[] = "outputs=eth1, wlan0,eth0;reboot,,eth1x\ninput=`id`\nsharing=yes\nnoise\n";
    struct sharingconf c = sharingconf_parse(text, strlen(text));
    struct sharingconf none = sharingconf_parse("", 0);
    static const char own[] = "input=eth0\noutputs=eth0,eth1\n";
    CHECK(!c.on && c.input[0] == '\0' && c.outputs == 3 && strcmp(c.output[2], "eth1x") == 0);
    CHECK(sharingconf_fault(&c) != NULL && sharingconf_fault(&none) != NULL && !none.on && none.outputs == 0);
    c = sharingconf_parse(own, strlen(own)); /* the input is never also an output */
    CHECK(c.outputs == 1 && strcmp(c.output[0], "eth1") == 0);
    c.outputs = 0;
    CHECK(strstr(sharingconf_fault(&c), "share to") != NULL);
}

static void test_sharing_status(void) {
    static const char text[] = "sharing: on\ninput: wlan0\noutput: eth1 10.42.2.1/24 link computers 2\n"
                               "output: eth0 10.42.1.1/24 no-link computers 0\ninterfaces: eth0 eth1 wlan0\n"
                               "conversations: 7\npassed_out: 1200\npassed_in: 900\nrefused: 3\n";
    struct sharingstat s = sharingstat_parse(text, strlen(text));
    struct sharingstat none = sharingstat_parse("", 0);
    CHECK(s.known && s.on && strcmp(s.input, "wlan0") == 0 && s.links == 3 && strcmp(s.link[2], "wlan0") == 0);
    CHECK(s.outputs == 2 && strcmp(s.output[0].name, "eth1") == 0 && s.output[0].link && s.output[0].computers == 2);
    CHECK(strcmp(s.output[0].address, "10.42.2.1/24") == 0 && !s.output[1].link);
    CHECK(s.conversations == 7 && s.passed_out == 1200 && s.passed_in == 900);
    CHECK(!none.known && !none.on && none.links == 0);
    s = sharingstat_parse("sharing: off\ninput: -\ninterfaces: eth0\n", 38);
    CHECK(s.known && !s.on && s.input[0] == '\0' && s.links == 1);
}

static void test_firewall_settings(void) {
    static const char text[] = "firewall=on\nping=off\nallow=tcp 22\nallow=udp 5000-5010\n";
    struct firewallconf c = firewallconf_parse(text, strlen(text));
    char out[POLICY_BYTES], line[48];
    CHECK(c.on && !c.ping && c.rules == 2 && !c.rule[0].udp && c.rule[0].lo == 22 && c.rule[0].hi == 22);
    CHECK(c.rule[1].udp && c.rule[1].lo == 5000 && c.rule[1].hi == 5010);
    CHECK(firewallconf_format(&c, out) == strlen(text) && strcmp(out, text) == 0);
    fwrule_line(&c.rule[0], line, sizeof line);
    CHECK(strcmp(line, "TCP 22  (SSH)") == 0);
    fwrule_line(&c.rule[1], line, sizeof line);
    CHECK(strcmp(line, "UDP 5000-5010") == 0);
    firewallconf_remove(&c, 0);
    CHECK(c.rules == 1 && c.rule[0].udp);
    firewallconf_remove(&c, 5);
    CHECK(c.rules == 1);
}

static void test_firewall_with_no_file_keeps_ssh_open(void) {
    struct firewallconf c = firewallconf_parse("", 0);
    CHECK(!c.on && c.ping && c.rules == 1 && c.rule[0].lo == 22 && !c.rule[0].udp);
}

static void test_firewall_settings_somebody_else_wrote(void) {
    static const char text[] = "firewall=on\nallow=tcp 0\nallow=tcp 70000\nallow=icmp 5\nallow=tcp 9-8\nallow=tcp 22; reboot\n"
                               "allow=tcp 80\nallow=tcp 80\nallow=udp x\n";
    struct firewallconf c = firewallconf_parse(text, strlen(text));
    CHECK(c.on && c.rules == 1 && c.rule[0].lo == 80);
}

static void test_ports_typed(void) {
    struct fwrule r = {0};
    struct firewallconf c = {0};
    CHECK(fwrule_typed("22", &r) && r.lo == 22 && r.hi == 22);
    CHECK(fwrule_typed(" 5000-5010 ", &r) && r.lo == 5000 && r.hi == 5010);
    CHECK(!fwrule_typed("", &r) && !fwrule_typed("ssh", &r) && !fwrule_typed("0", &r) && !fwrule_typed("65536", &r));
    CHECK(!fwrule_typed("10-", &r) && !fwrule_typed("-10", &r) && !fwrule_typed("22 23", &r) && !fwrule_typed("9-8", &r));
    for (uint32_t i = 0; i < POLICY_RULES; i++) {
        r.lo = r.hi = (uint16_t)(100 + i);
        CHECK(firewallconf_add(&c, &r));
    }
    r.lo = r.hi = 9;
    CHECK(!firewallconf_add(&c, &r) && c.rules == POLICY_RULES);
}

static void test_refused(void) {
    CHECK(firewall_refused("firewall: on\nping: on\nallow: tcp 22\nrefused: 41\n") == 41);
    CHECK(firewall_refused("") == 0 && firewall_refused("refused 4\n") == 0);
}

int main(void) {
    test_names();
    test_sharing_settings();
    test_sharing_settings_somebody_else_wrote();
    test_sharing_status();
    test_firewall_settings();
    test_firewall_with_no_file_keeps_ssh_open();
    test_firewall_settings_somebody_else_wrote();
    test_ports_typed();
    test_refused();
    if (failures == 0) {
        printf("policyconf_test: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
