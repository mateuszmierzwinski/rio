/* The panel's Wi-Fi sheet (wifisheet.h): its places, what a press comes to,
 * its height and its picture, for a card that is there, off, and not there. */
#include <stdio.h>
#include <string.h>

#include "wifisheet.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

#define STATUS \
    "adapter=yes\nwifi=on\nstate=joined\nnetwork=Home\nchannel=44\nsignal=-56\n" \
    "net=-56 44 WPA2 1 Home\nnet=-61 6 WPA2 0 Example net\nnet=-72 11 WPA2 1 Workshop\nnet=-80 1 open 0 Cafe\n"

static struct wifistat parsed(const char *text) {
    struct wifistat s;
    (void)wifistat_parse(text, strlen(text), &s);
    return s;
}

static void test_places(void) {
    struct wifistat s = parsed(STATUS), none = parsed("adapter=no\n");
    uint32_t index = 99;
    int32_t h = wifisheet_height(&s);
    CHECK(wifisheet_part_at(&s, 100, 10, &index) == WIFISHEET_SWITCH);
    CHECK(wifisheet_part_at(&s, 100, 115, &index) == WIFISHEET_NETWORK && index == 0);
    CHECK(wifisheet_part_at(&s, 100, 115 + 3 * 30, &index) == WIFISHEET_NETWORK && index == 3);
    CHECK(wifisheet_part_at(&s, 100, h - 10, &index) == WIFISHEET_SETTINGS);
    CHECK(wifisheet_part_at(&s, 100, 55, &index) == WIFISHEET_NOTHING && wifisheet_part_at(&s, 100, h, &index) == WIFISHEET_NOTHING);
    CHECK(wifisheet_part_at(&s, -1, 10, &index) == WIFISHEET_NOTHING && wifisheet_part_at(&s, WIFISHEET_WIDTH, 10, &index) == WIFISHEET_NOTHING);
    CHECK(wifisheet_height(&s) == wifisheet_height(&none) + 3 * 30); /* four networks against one line of words */
    CHECK(wifisheet_part_at(&none, 100, 115, &index) == WIFISHEET_NOTHING);
    CHECK(wifisheet_part_at(&none, 100, wifisheet_height(&none) - 10, &index) == WIFISHEET_SETTINGS);
}

static void test_presses(void) {
    struct wifistat s = parsed(STATUS), none = parsed("adapter=no\n");
    struct wificonf conf = {.keep = true, .band = WIFI_BAND_5, .revision = 4};
    char name[WIFI_NAME] = "x";
    snprintf(conf.network, sizeof conf.network, "Home");
    CHECK(wifisheet_press(&s, WIFISHEET_SWITCH, 0, &conf, name) == WIFISHEET_WRITE && conf.off && name[0] == '\0');
    CHECK(wifisheet_press(&s, WIFISHEET_SWITCH, 0, &conf, name) == WIFISHEET_WRITE && !conf.off);
    CHECK(wifisheet_press(&s, WIFISHEET_NETWORK, 2, &conf, name) == WIFISHEET_WRITE && strcmp(conf.network, "Workshop") == 0);
    CHECK(conf.keep && conf.band == WIFI_BAND_5); /* the rest of the settings stays */
    CHECK(wifisheet_press(&s, WIFISHEET_NETWORK, 1, &conf, name) == WIFISHEET_OPEN && strcmp(name, "Example net") == 0);
    CHECK(strcmp(conf.network, "Workshop") == 0); /* a network with no key kept changes nothing here */
    CHECK(wifisheet_press(&s, WIFISHEET_NETWORK, 3, &conf, name) == WIFISHEET_OPEN && strcmp(name, "Cafe") == 0);
    CHECK(wifisheet_press(&s, WIFISHEET_NETWORK, 4, &conf, name) == WIFISHEET_NO_DEED);
    CHECK(wifisheet_press(&s, WIFISHEET_SETTINGS, 0, &conf, name) == WIFISHEET_OPEN && name[0] == '\0');
    CHECK(wifisheet_press(&s, WIFISHEET_NOTHING, 0, &conf, name) == WIFISHEET_NO_DEED);
    CHECK(wifisheet_press(&none, WIFISHEET_SWITCH, 0, &conf, name) == WIFISHEET_NO_DEED && !conf.off);
    CHECK(wifisheet_press(&none, WIFISHEET_NETWORK, 0, &conf, name) == WIFISHEET_NO_DEED);
    CHECK(wifisheet_press(&none, WIFISHEET_SETTINGS, 0, &conf, name) == WIFISHEET_OPEN);
}

/* More networks than the sheet has room for: the first eight, and its picture stays inside its surface. */
static void test_the_picture(void) {
    static uint32_t px[WIFISHEET_WIDTH * 500 + 2];
    char many[1024] = "adapter=yes\nwifi=on\nstate=idle\n";
    struct wifistat s, off = parsed("adapter=yes\nwifi=off\nstate=off\nnet=-50 1 WPA2 1 a\n");
    struct canvas c = {.px = px + 1, .width = WIFISHEET_WIDTH, .stride = WIFISHEET_WIDTH};
    uint32_t index = 0;
    for (unsigned i = 0; i < 20u; i++) {
        sprintf(many + strlen(many), "net=-%u 1 WPA2 0 net %u\n", 40u + i, i);
    }
    s = parsed(many);
    CHECK(s.count == 20 && wifisheet_height(&s) == wifisheet_height(&off) + 7 * 30 && wifisheet_height(&s) <= 500);
    CHECK(wifisheet_part_at(&s, 100, 115 + 7 * 30, &index) == WIFISHEET_NETWORK && index == 7);
    CHECK(wifisheet_part_at(&s, 100, 115 + 8 * 30 + 12, &index) == WIFISHEET_SETTINGS);
    CHECK(wifisheet_part_at(&off, 100, 115, &index) == WIFISHEET_NOTHING); /* off: its networks are not there to press */
    c.height = wifisheet_height(&s);
    px[0] = px[WIFISHEET_WIDTH * c.height + 1] = 0x12345678u;
    wifisheet_draw(&c, NULL, &s, WIFISHEET_NETWORK, 7);
    wifisheet_draw(&c, NULL, &off, WIFISHEET_SETTINGS, 0);
    CHECK(px[0] == 0x12345678u && px[WIFISHEET_WIDTH * c.height + 1] == 0x12345678u);
    CHECK(wifisheet_bars(-40) == 3 && wifisheet_bars(-60) == 3 && wifisheet_bars(-61) == 2 && wifisheet_bars(-75) == 2 && wifisheet_bars(-90) == 1);
}

static void test_the_hotspots_switch(void) {
    struct wifistat s = {.adapter = true};
    struct wificonf conf = {0};
    char name[WIFI_NAME] = "x";
    uint32_t index = 9;
    snprintf(s.state, sizeof s.state, "idle");
    CHECK(wifisheet_part_at(&s, 100, 85, &index) == WIFISHEET_HOTSPOT);
    /* never set up: its name and password are given in System Settings */
    CHECK(wifisheet_press(&s, WIFISHEET_HOTSPOT, 0, &conf, name) == WIFISHEET_OPEN && !conf.hotspot && name[0] == '\0');
    snprintf(conf.hotspot_name, sizeof conf.hotspot_name, "RIO spot");
    conf.off = true;
    CHECK(wifisheet_press(&s, WIFISHEET_HOTSPOT, 0, &conf, name) == WIFISHEET_WRITE && conf.hotspot && !conf.off);
    snprintf(s.state, sizeof s.state, "hotspot");
    s.count = 3; /* networks heard before: not listed while it is a hotspot */
    CHECK(wifisheet_part_at(&s, 100, 115, &index) == WIFISHEET_NOTHING);
    CHECK(wifisheet_press(&s, WIFISHEET_HOTSPOT, 0, &conf, name) == WIFISHEET_WRITE && !conf.hotspot);
    s.adapter = false;
    CHECK(wifisheet_press(&s, WIFISHEET_HOTSPOT, 0, &conf, name) == WIFISHEET_NO_DEED);
}

int main(void) {
    test_the_hotspots_switch();
    test_places();
    test_presses();
    test_the_picture();
    if (failures != 0) {
        printf("wifisheet_test: %d FAILED\n", failures);
        return 1;
    }
    printf("wifisheet_test: ok\n");
    return 0;
}
