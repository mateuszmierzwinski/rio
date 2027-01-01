#include <string.h>

#include "core/wififrame.h"
#include "ktest.h"

static uint8_t out[WIFIFRAME_OUT_MAX], scratch[WIFIFRAME_ETH_MAX];
static struct {
    uint32_t count, len;
    uint8_t eth[WIFIFRAME_ETH_MAX];
} got;

static void keep(void *ctx, const uint8_t *eth, uint32_t len) {
    (void)ctx;
    got.count++, got.len = len;
    memcpy(got.eth, eth, len);
}

static void test_a_frame_out(void) {
    const struct wififrame_link l = {.interface = 1, .station = 4, .qos = true};
    uint8_t eth[14 + 3] = {1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 0x08, 0x00, 7, 8, 9};
    uint32_t n = wififrame_out(&l, eth, sizeof eth, out, sizeof out);
    KTEST_CHECK(n == 35u && out[0] == 35 && out[1] == 0 && out[2] == 1 && out[3] == 0);
    KTEST_CHECK(out[4] == 3 && out[5] == 0 && out[8] == 0 && out[12] == 1 && out[18] == 2);
    KTEST_CHECK(out[24] == 0x08 && out[25] == 0x00 && out[26] == 1 && out[27] == 0 && out[28] == 1 && out[29] == 4);
    KTEST_CHECK(out[32] == 7 && out[34] == 9);
    KTEST_CHECK(wififrame_out(&(struct wififrame_link){0}, eth, sizeof eth, out, sizeof out) == 35u && out[27] == 0xff);
}

static void test_frames_out_that_are_refused_and_the_packets_edge(void) {
    const struct wififrame_link l = {0};
    static uint8_t eth[WIFIFRAME_ETH_MAX + 1];
    uint32_t n;
    KTEST_CHECK(wififrame_out(&l, eth, 13, out, sizeof out) == 0u);
    KTEST_CHECK(wififrame_out(&l, eth, WIFIFRAME_ETH_MAX + 1u, out, sizeof out) == 0u);
    KTEST_CHECK(wififrame_out(&l, eth, 100, out, 100) == 0u);
    KTEST_CHECK(wififrame_out(&l, eth, WIFIFRAME_ETH_MAX, out, sizeof out) == WIFIFRAME_OUT_HEAD + 1500u);
    n = wififrame_out(&l, eth, 14u + 512u - 32u, out, sizeof out); /* would be 512 bytes: one more goes */
    KTEST_CHECK(n == 513u && out[0] == 0x00 && out[1] == 0x02);
}

/* A data unit: the firmware's head, an 802.11 frame from the access point, then `body`. */
static uint32_t unit(uint8_t *u, uint8_t control0, uint8_t control1, const uint8_t *body, uint32_t n) {
    uint8_t *f = u + 60;
    memset(u, 0, 60 + 24);
    u[48] = 1u << 6;
    f[0] = control0, f[1] = control1;
    memset(f + 4, 0x22, 6);  /* to */
    memset(f + 10, 0x33, 6); /* the access point */
    memset(f + 16, 0x44, 6); /* from */
    memcpy(f + 24, body, n);
    u[0] = (uint8_t)(24 + n), u[1] = (uint8_t)((24 + n) >> 8);
    return 60 + 24 + n;
}

static const uint8_t ip_body[] = {0xaa, 0xaa, 3, 0, 0, 0, 0x08, 0x00, 5, 6, 7};

static void test_a_frame_in(void) {
    static uint8_t u[256], body[64];
    uint32_t n = unit(u, 0x08, 0x02, ip_body, sizeof ip_body);
    got.count = 0;
    KTEST_CHECK(wififrame_in(u, n + 8u, scratch, keep, NULL) == WIFIFRAME_TRAFFIC); /* bytes after the frame are not its */
    KTEST_CHECK(got.count == 1 && got.len == 14u + 3u && got.eth[0] == 0x22 && got.eth[6] == 0x44);
    KTEST_CHECK(got.eth[12] == 0x08 && got.eth[13] == 0x00 && got.eth[14] == 5 && got.eth[16] == 7);
    memset(body, 0, sizeof body); /* QoS, a control field, the cipher's head, then the same */
    memcpy(body + 2 + 4 + 8, ip_body, sizeof ip_body);
    n = unit(u, 0x88, 0x02 | 0x40 | 0x80, body, 14 + sizeof ip_body);
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_TRAFFIC && got.count == 2 && got.len == 17u);
}

static void test_the_handshakes_frames_and_messages(void) {
    static uint8_t u[256];
    const uint8_t eapol[] = {0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e, 1, 3, 0, 0};
    uint32_t n = unit(u, 0x08, 0x02, eapol, sizeof eapol);
    got.count = 0;
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_HANDSHAKE && got.count == 0);
    u[2] = 0x11;
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_MESSAGE);
    KTEST_CHECK(wififrame_in(u, 3, scratch, keep, NULL) == WIFIFRAME_MESSAGE);
    KTEST_CHECK(wififrame_in(NULL, 0, scratch, keep, NULL) == WIFIFRAME_MESSAGE);
}

static void test_several_frames_in_one(void) {
    static uint8_t u[256], body[128];
    uint32_t at = 2, n;
    memset(body, 0, sizeof body);
    body[0] = 0x80; /* QoS control: a bundle */
    for (uint32_t i = 0; i < 2; i++) {
        uint8_t *s = body + at;
        memset(s, 0x50 + (int)i, 6), memset(s + 6, 0x60 + (int)i, 6);
        s[12] = 0, s[13] = (uint8_t)(8 + 5); /* SNAP and five bytes */
        memcpy(s + 14, ip_body, 8);
        memset(s + 22, 0x70 + (int)i, 5);
        at += 14 + 13 + 1; /* padded to four */
    }
    n = unit(u, 0x88, 0x02, body, at - 1);
    got.count = 0;
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_TRAFFIC && got.count == 2);
    KTEST_CHECK(got.len == 14u + 5u && got.eth[0] == 0x51 && got.eth[6] == 0x61 && got.eth[12] == 0x08 && got.eth[14] == 0x71);
    body[2 + 13] = 200; /* the first says more than is there: nothing is handed on */
    n = unit(u, 0x88, 0x02, body, at - 1);
    got.count = 0;
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_TRAFFIC && got.count == 0);
}

static void test_units_with_nothing_for_anyone(void) {
    static uint8_t u[256];
    uint32_t n = unit(u, 0x08, 0x02, ip_body, sizeof ip_body);
    got.count = 0;
    u[48] = 0; /* not for the host */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    n = unit(u, 0x80, 0x00, ip_body, sizeof ip_body); /* a beacon */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    n = unit(u, 0x48, 0x02, ip_body, sizeof ip_body); /* a frame of no data */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    n = unit(u, 0x08, 0x01, ip_body, sizeof ip_body); /* to the network, not from it */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    n = unit(u, 0x08, 0x02, (const uint8_t *)"\x01\x02\x03\x04\x05\x06\x07\x08", 8); /* no SNAP head */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    n = unit(u, 0x88, 0x42, ip_body, 4); /* cut inside its heads */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    KTEST_CHECK(wififrame_in(u, 70, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    KTEST_CHECK(got.count == 0);
}

static void test_an_access_points_stations(void) {
    static struct wififrame_ap ap;
    const uint8_t one[6] = {2, 0, 0, 0, 0, 1}, two[6] = {2, 0, 0, 0, 0, 2}, none[6] = {2, 0, 0, 0, 0, 9};
    uint8_t mac[6] = {2, 0, 0, 0, 1, 0};
    memset(&ap, 0, sizeof ap);
    KTEST_CHECK(wififrame_ap_station(&ap, one) == -1);
    KTEST_CHECK(wififrame_ap_put(&ap, 3, one) && wififrame_ap_put(&ap, 0, two));
    KTEST_CHECK(wififrame_ap_station(&ap, one) == 3 && wififrame_ap_station(&ap, two) == 0 && wififrame_ap_station(&ap, none) == -1);
    KTEST_CHECK(wififrame_ap_put(&ap, 5, one) && wififrame_ap_station(&ap, one) == 5); /* it joined anew: one place, the new index */
    KTEST_CHECK(wififrame_ap_put(&ap, 5, none) && wififrame_ap_station(&ap, one) == -1 && wififrame_ap_station(&ap, none) == 5);
    wififrame_ap_drop(&ap, 5);
    wififrame_ap_drop(&ap, 7); /* nobody's: nothing happens */
    KTEST_CHECK(wififrame_ap_station(&ap, none) == -1 && wififrame_ap_station(&ap, two) == 0);
    for (uint8_t i = 1; i < WIFIFRAME_STATIONS; i++) {
        mac[5] = i;
        KTEST_CHECK(wififrame_ap_put(&ap, i, mac));
    }
    mac[5] = 99;
    KTEST_CHECK(!wififrame_ap_put(&ap, 20, mac)); /* no room for a ninth */
}

static void test_an_access_points_frames_out(void) {
    static struct wififrame_ap ap;
    const uint8_t phone[6] = {2, 0, 0, 0, 0, 1};
    uint8_t eth[14 + 2] = {2, 0, 0, 0, 0, 1, 2, 2, 2, 2, 2, 2, 0x08, 0x00, 7, 8};
    memset(&ap, 0, sizeof ap);
    ap.interface = 1, ap.broadcast = 9;
    KTEST_CHECK(wififrame_out_ap(&ap, eth, sizeof eth, out, sizeof out) == 0u); /* to nobody of this network */
    (void)wififrame_ap_put(&ap, 4, phone);
    KTEST_CHECK(wififrame_out_ap(&ap, eth, sizeof eth, out, sizeof out) == 34u && out[28] == 1 && out[29] == 4 && out[27] == 0xff);
    memset(eth, 0xff, 6); /* to everybody */
    KTEST_CHECK(wififrame_out_ap(&ap, eth, sizeof eth, out, sizeof out) == 34u && out[29] == 9 && out[26] == 1);
    eth[0] = 0x01, eth[1] = 0x00, eth[2] = 0x5e; /* to a group */
    KTEST_CHECK(wififrame_out_ap(&ap, eth, sizeof eth, out, sizeof out) == 34u && out[29] == 9);
    KTEST_CHECK(wififrame_out_ap(&ap, eth, 10, out, sizeof out) == 0u);
}

static void test_an_access_points_frames_in(void) {
    static uint8_t u[256];
    static struct wififrame_ap ap;
    const uint8_t eapol[] = {0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e, 1, 3};
    const uint8_t station[6] = {0x33, 0x33, 0x33, 0x33, 0x33, 0x33};
    uint32_t n = unit(u, 0x08, 0x01, ip_body, sizeof ip_body); /* from a station (0x33..) to the access point (0x22..) */
    memset(&ap, 0, sizeof ap);
    memset(ap.own, 0x22, 6);
    got.count = 0;
    KTEST_CHECK(wififrame_in_ap(&ap, u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING && got.count == 0u); /* nobody has joined */
    (void)wififrame_ap_put(&ap, 4, station);
    KTEST_CHECK(wififrame_in_ap(&ap, u, n, scratch, keep, NULL) == WIFIFRAME_TRAFFIC && got.count == 1u && got.len == 14u + 3u);
    KTEST_CHECK(got.eth[0] == 0x44 && got.eth[6] == 0x33 && got.eth[12] == 0x08 && got.eth[14] == 5); /* to: the third address; from: the second */
    KTEST_CHECK(wififrame_in(u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING && got.count == 1u); /* a station does not take it */
    ap.own[0] = 0x23; /* a frame to another access point on the same channel */
    KTEST_CHECK(wififrame_in_ap(&ap, u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING && got.count == 1u);
    ap.own[0] = 0x22;
    n = unit(u, 0x08, 0x02, ip_body, sizeof ip_body); /* from another access point */
    KTEST_CHECK(wififrame_in_ap(&ap, u, n, scratch, keep, NULL) == WIFIFRAME_NOTHING && got.count == 1u);
    n = unit(u, 0x08, 0x01, eapol, sizeof eapol);
    KTEST_CHECK(wififrame_in_ap(&ap, u, n, scratch, keep, NULL) == WIFIFRAME_HANDSHAKE && got.count == 1u);
    n = unit(u, 0xb0, 0x00, ip_body, 6); /* an authentication frame, from anybody */
    u[48] |= 1u << 1;
    KTEST_CHECK(wififrame_in_ap(&ap, u, n, scratch, keep, NULL) == WIFIFRAME_MESSAGE && got.count == 1u);
    KTEST_CHECK(wififrame_in_ap(&ap, u, 40, scratch, keep, NULL) == WIFIFRAME_NOTHING);
    KTEST_CHECK(wififrame_in_ap(&ap, NULL, 0, scratch, keep, NULL) == WIFIFRAME_MESSAGE);
}

int main(void) {
    KTEST_RUN(test_a_frame_out);
    KTEST_RUN(test_frames_out_that_are_refused_and_the_packets_edge);
    KTEST_RUN(test_a_frame_in);
    KTEST_RUN(test_the_handshakes_frames_and_messages);
    KTEST_RUN(test_several_frames_in_one);
    KTEST_RUN(test_units_with_nothing_for_anyone);
    KTEST_RUN(test_an_access_points_stations);
    KTEST_RUN(test_an_access_points_frames_out);
    KTEST_RUN(test_an_access_points_frames_in);
    return ktest_failures();
}
