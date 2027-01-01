/* The Wi-Fi view's two files (wifistat.h): the service's status and the
 * settings, with what a service might write and what somebody else might. */
#include <stdio.h>
#include <string.h>

#include "wifistat.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static struct wifistat parsed(const char *text) {
    struct wifistat s;
    (void)wifistat_parse(text, strlen(text), &s);
    return s;
}

static void test_names(void) {
    CHECK(wifi_name_ok("Home net 5G") && wifi_name_ok("a") && wifi_name_ok("12345678901234567890123456789012"));
    CHECK(!wifi_name_ok("") && !wifi_name_ok("123456789012345678901234567890123"));
    CHECK(!wifi_name_ok("a\nwifi=off") && !wifi_name_ok("tab\t") && !wifi_name_ok("del\x7f"));
}

static void test_status(void) {
    struct wifistat s = parsed("adapter=yes\nwifi=on\nstate=joined\nnetwork=Home net\nchannel=44\nsignal=-56\n"
                               "address=02:00:00:00:00:09\nfirmware=fw\nnet=-56 44 WPA2 1 Home net\nnet=-80 1 open 0 b c\n");
    char line[WIFI_LINE], row[96];
    CHECK(s.adapter && !s.off && strcmp(s.state, "joined") == 0 && strcmp(s.network, "Home net") == 0);
    CHECK(s.channel == 44 && s.signal == -56 && strcmp(s.address, "02:00:00:00:00:09") == 0 && s.count == 2);
    CHECK(strcmp(s.net[0].name, "Home net") == 0 && s.net[0].wpa2 && s.net[0].known && s.net[0].channel == 44);
    CHECK(strcmp(s.net[1].name, "b c") == 0 && !s.net[1].wpa2 && !s.net[1].known && s.net[1].signal == -80);
    wifistat_says(&s, line);
    CHECK(strcmp(line, "Joined to Home net: channel 44 (5 GHz), -56 dBm") == 0);
    wifistat_net_line(&s, &s.net[0], row, sizeof row);
    CHECK(strcmp(row, "Home net  (strong, 5 GHz, joined)") == 0);
    wifistat_net_line(&s, &s.net[1], row, sizeof row);
    CHECK(strcmp(row, "b c  (weak, 2.4 GHz, cannot be joined (not WPA2))") == 0);
}

static void test_no_card_and_states(void) {
    struct wifistat s;
    char line[WIFI_LINE];
    CHECK(!wifistat_parse(NULL, 0, &s) && !s.adapter && s.count == 0);
    wifistat_says(&s, line);
    CHECK(strcmp(line, "USB Wi-Fi card is not detected.") == 0);
    s = parsed("adapter=yes\nstate=wrong-password\nnetwork=Home\n");
    wifistat_says(&s, line);
    CHECK(strcmp(line, "Home did not accept the password. Type it again.") == 0);
    s = parsed("adapter=yes\nwifi=off\nstate=off\nnetwork=Home\n");
    wifistat_says(&s, line);
    CHECK(s.off && strcmp(line, "Wi-Fi is off.") == 0);
    s = parsed("adapter=yes\nstate=something-new\n");
    wifistat_says(&s, line);
    CHECK(strcmp(line, "The link is down. Trying again.") == 0);
    s = parsed("adapter=no\nstate=stopped\n");
    wifistat_says(&s, line);
    CHECK(!s.adapter && strcmp(line, "The Wi-Fi service is not running.") == 0);
    s = parsed("adapter=yes\nstate=joining\n");
    wifistat_says(&s, line);
    CHECK(strcmp(line, "Joining The network...") == 0);
}

/* What somebody else might have written: none of it believed. */
static void test_hostile_status(void) {
    char many[WIFI_NETS * 2u * 24u + 32u] = "adapter=yes\n";
    struct wifistat s = parsed("adapter=yes\nnet=x 44 WPA2 1 a\nnet=-56 y WPA2 1 b\nnet=-56 44 WPA2 1 \nnet=-56 44\nnet=\n"
                               "net=-999999999999 1 WPA2 1 c\nnet=-50 1 WPA2 1 tab\there\nstate=a-word-far-too-long-to-be-a-state\n"
                               "network=123456789012345678901234567890123\nchannel=4x\nnet=-50 1 WPA2 1 ok\n");
    CHECK(s.count == 1 && strcmp(s.net[0].name, "ok") == 0 && s.state[0] == '\0' && s.network[0] == '\0' && s.channel == 0);
    for (uint32_t i = 0; i < WIFI_NETS * 2u; i++) {
        sprintf(many + strlen(many), "net=-50 1 WPA2 0 n%u\n", (unsigned)i);
    }
    s = parsed(many);
    CHECK(s.count == WIFI_NETS);
    memset(many, 'a', sizeof many - 1u), many[sizeof many - 1u] = '\0'; /* one line longer than any room */
    s = parsed(many);
    CHECK(!s.adapter && s.count == 0);
}

static void test_conf(void) {
    const char *text = "wifi=off\nnetwork=Home net\naddress=keep\nband=2.4\nrevision=41\nhotspot=off\nhotspot_name=\nhotspot_channel=0\nhotspot_guard=wpa2\n";
    struct wificonf c = wificonf_parse(text, strlen(text)), none = wificonf_parse("", 0);
    char out[WIFI_CONF_BYTES];
    CHECK(c.off && strcmp(c.network, "Home net") == 0 && c.keep && c.band == WIFI_BAND_2G4 && c.revision == 41);
    CHECK(!none.off && none.network[0] == '\0' && !none.keep && none.band == WIFI_BAND_ANY && none.revision == 0);
    CHECK(wificonf_format(&c, out) == strlen(text) && strcmp(out, text) == 0);
    c.band = WIFI_BAND_ANY, c.off = false, c.keep = false;
    CHECK(wificonf_format(&c, out) > 0 && strcmp(out, "wifi=on\nnetwork=Home net\naddress=dhcp\nrevision=41\nhotspot=off\nhotspot_name=\nhotspot_channel=0\nhotspot_guard=wpa2\n") == 0);
    strcpy(c.network, "a\nwifi=off");
    CHECK(wificonf_format(&c, out) == 0);
    c = wificonf_parse("network=a\tb\nband=6\nrevision=-3\nrevision=x\n", 43);
    CHECK(c.network[0] == '\0' && c.band == WIFI_BAND_ANY && c.revision == 0);
}

static void test_the_hotspots_lines_and_states(void) {
    const char *text = "wifi=on\nnetwork=Home net\nhotspot=on\nhotspot_name=RIO spot\nhotspot_channel=11\nhotspot_extra=1\n";
    struct wificonf c = wificonf_parse(text, strlen(text));
    char out[WIFI_CONF_BYTES], line[WIFI_LINE];
    struct wifistat s;
    CHECK(c.hotspot && strcmp(c.hotspot_name, "RIO spot") == 0 && c.hotspot_channel == 11 && strcmp(c.network, "Home net") == 0);
    CHECK(wificonf_format(&c, out) > 0 && strstr(out, "hotspot=on\nhotspot_name=RIO spot\nhotspot_channel=11\n") != NULL);
    CHECK(!c.hotspot_portal && wificonf_parse("hotspot_guard=portal\n", 21).hotspot_portal);
    c.hotspot_portal = true;
    CHECK(wificonf_format(&c, out) > 0 && strstr(out, "hotspot_guard=portal\n") != NULL);
    c = wificonf_parse("hotspot=yes\nhotspot_channel=14\nhotspot_name=a\tb\n", 44);
    CHECK(!c.hotspot && c.hotspot_channel == 0 && c.hotspot_name[0] == '\0'); /* only "on"; 1 to 13; a plain name */
    snprintf(c.hotspot_name, sizeof c.hotspot_name, "bad\nname");
    CHECK(wificonf_format(&c, out) == 0);
    text = "adapter=yes\nwifi=on\nstate=hotspot\nnetwork=RIO spot\nchannel=6\nsignal=0\nstations=2\n";
    (void)wifistat_parse(text, strlen(text), &s);
    wifistat_says(&s, line);
    CHECK(s.stations == 2 && strcmp(line, "Hotspot RIO spot is on: channel 6, 2 joined") == 0);
    text = "adapter=yes\nwifi=on\nstate=hotspot-no-key\n";
    (void)wifistat_parse(text, strlen(text), &s);
    wifistat_says(&s, line);
    CHECK(strstr(line, "no name or no password") != NULL);
}

int main(void) {
    test_the_hotspots_lines_and_states();
    test_names();
    test_status();
    test_no_card_and_states();
    test_hostile_status();
    test_conf();
    if (failures != 0) {
        printf("wifistat_test: %d FAILED\n", failures);
        return 1;
    }
    printf("wifistat_test: ok\n");
    return 0;
}
