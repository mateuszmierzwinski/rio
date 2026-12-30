/* usbaudio: a sound device's configuration read for its streams. */
#include "core/usbaudio.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"
#include "usbaudio_cmedia.h"

/* A headset: control, playback (alt 1: stereo 16-bit, 44.1 and 48 kHz, endpoint
 * 0x01 of 200 bytes), recording (alt 1: mono, which does not fit; alt 2:
 * stereo 16-bit at any rate from 8 to 48 kHz, endpoint 0x82 of 196). */
static const uint8_t HEADSET[] = {
    9, 2, 0, 0, 3, 1, 0, 0x80, 50,                    /* configuration; the total is put in by the test */
    9, 4, 0, 0, 0, 1, 1, 0, 0,                        /* interface 0: AudioControl */
    9, 0x24, 1, 0x00, 0x01, 9, 0, 1, 1,               /* its header (shortened) */
    9, 4, 1, 0, 0, 1, 2, 0, 0,                        /* interface 1 setting 0: nothing */
    9, 4, 1, 1, 1, 1, 2, 0, 0,                        /* interface 1 setting 1 */
    7, 0x24, 1, 1, 1, 1, 0,                           /* AS_GENERAL */
    14, 0x24, 2, 1, 2, 2, 16, 2, 0x44, 0xac, 0, 0x80, 0xbb, 0, /* FORMAT_TYPE: 44100, 48000 */
    9, 5, 0x01, 0x09, 200, 0, 1, 0, 0,                /* endpoint 1 OUT, isochronous adaptive */
    7, 0x25, 1, 0x01, 0, 0, 0,                        /* its class descriptor: the rate can be set */
    9, 4, 2, 0, 0, 1, 2, 0, 0,                        /* interface 2 setting 0 */
    9, 4, 2, 1, 1, 1, 2, 0, 0,                        /* interface 2 setting 1: mono */
    11, 0x24, 2, 1, 1, 2, 16, 1, 0x80, 0x3e, 0,
    9, 5, 0x82, 0x05, 100, 0, 1, 0, 0,
    9, 4, 2, 2, 1, 1, 2, 0, 0,                        /* interface 2 setting 2: stereo, a range */
    14, 0x24, 2, 1, 2, 2, 16, 0, 0x40, 0x1f, 0, 0x80, 0xbb, 0, /* 8000 to 48000 */
    9, 5, 0x82, 0x05, 196, 0, 1, 0, 0,
    7, 0x25, 1, 0x00, 0, 0, 0,
};

static uint8_t config[sizeof HEADSET];

static void a_headset(void) {
    memcpy(config, HEADSET, sizeof config);
    config[2] = (uint8_t)sizeof config;
    config[3] = (uint8_t)(sizeof config >> 8);
}

static void test_the_playback_stream_is_found(void) {
    struct usbaudio_stream s;
    a_headset();
    KTEST_CHECK(usbaudio_find(config, sizeof config, false, &s) == KERR_OK);
    KTEST_CHECK(s.configuration == 1 && s.interface == 1 && s.setting == 1 && s.endpoint == 0x01);
    KTEST_CHECK(s.max_packet == 200 && s.b_interval == 1 && s.channels == 2 && s.bits == 16 && s.rate_is_set);
    KTEST_CHECK(s.rates == 2 && !s.any_rate_between && s.rate[0] == 44100 && s.rate[1] == 48000);
    KTEST_CHECK(usbaudio_takes(&s, 48000) && usbaudio_takes(&s, 44100) && !usbaudio_takes(&s, 32000));
}

/* A sound card that plays asynchronously has a second isochronous endpoint
 * in its playing interface, coming in: three bytes of rate feedback (a
 * Sound Blaster X-Fi HD, on the board, 2026-12-29). It is not a microphone. */
static void test_a_feedback_endpoint_is_no_microphone(void) {
    static const uint8_t card[] = {
        9, 2, 0, 0, 2, 1, 0, 0x80, 50,
        9, 4, 1, 1, 2, 1, 2, 0, 0,                        /* interface 1 setting 1: plays */
        14, 0x24, 2, 1, 2, 2, 16, 2, 0x44, 0xac, 0, 0x80, 0xbb, 0,
        9, 5, 0x01, 0x05, 196, 0, 1, 0, 0x81,             /* endpoint 1 OUT, asynchronous */
        9, 5, 0x81, 0x11, 3, 0, 1, 2, 0,                  /* endpoint 1 IN: isochronous, usage feedback */
    };
    struct usbaudio_stream s;
    memcpy(config, card, sizeof card);
    config[2] = (uint8_t)sizeof card;
    config[3] = 0;
    KTEST_CHECK(usbaudio_find(config, sizeof card, true, &s) == KERR_NOENT);
    KTEST_CHECK(usbaudio_find(config, sizeof card, false, &s) == KERR_OK && s.endpoint == 0x01 && s.max_packet == 196);
}

/* A microphone with one channel only (most headsets, most webcams) is taken as it is. */
static void test_a_one_channel_microphone_is_taken(void) {
    struct usbaudio_stream s;
    a_headset();
    KTEST_CHECK(usbaudio_find(config, sizeof config - 39u, true, &s) == KERR_OK); /* cut before setting 2 */
    KTEST_CHECK(s.interface == 2 && s.setting == 1 && s.endpoint == 0x82 && s.channels == 1 && s.max_packet == 100);
    KTEST_CHECK(usbaudio_takes(&s, 16000) && !usbaudio_takes(&s, 48000));
}

static void test_the_recording_stream_passes_the_setting_that_does_not_fit(void) {
    struct usbaudio_stream s;
    a_headset();
    KTEST_CHECK(usbaudio_find(config, sizeof config, true, &s) == KERR_OK);
    KTEST_CHECK(s.interface == 2 && s.setting == 2 && s.endpoint == 0x82 && s.max_packet == 196 && !s.rate_is_set);
    KTEST_CHECK(s.any_rate_between && usbaudio_takes(&s, 8000) && usbaudio_takes(&s, 22050) && !usbaudio_takes(&s, 96000));
}

static void test_what_is_not_a_sound_device_has_none(void) {
    static const uint8_t keyboard[] = {9, 2, 25, 0, 1, 1, 0, 0xa0, 50, 9, 4, 0, 0, 1, 3, 1, 1, 0, 7, 5, 0x81, 3, 8, 0, 10};
    struct usbaudio_stream s;
    KTEST_CHECK(usbaudio_find(keyboard, sizeof keyboard, false, &s) == KERR_NOENT);
    KTEST_CHECK(usbaudio_find(keyboard, 4, false, &s) == KERR_INVAL);
    KTEST_CHECK(usbaudio_find((const uint8_t *)"\x09\x04", 2, false, &s) == KERR_INVAL);
}

/* Bytes a device made up: nothing is read past the end, nothing believed that does not add up. */
static void test_lying_lengths_are_not_followed(void) {
    struct usbaudio_stream s;
    a_headset();
    KTEST_CHECK(usbaudio_find(config, 60, false, &s) == KERR_NOENT); /* cut before the playback endpoint */
    a_headset();
    config[45 + 0] = 0;                                               /* a descriptor of no length: the walk ends */
    KTEST_CHECK(usbaudio_find(config, sizeof config, false, &s) == KERR_NOENT);
    a_headset();
    config[52 + 7] = 40;                                              /* forty rates in a fourteen-byte descriptor */
    KTEST_CHECK(usbaudio_find(config, sizeof config, false, &s) == KERR_NOENT ||
                s.interface != 1);
    a_headset();
    config[2] = 0xff, config[3] = 0xff;                               /* a total far past what was read */
    KTEST_CHECK(usbaudio_find(config, sizeof config, false, &s) == KERR_OK && s.endpoint == 0x01);
}

static void test_the_rate_request_and_the_packets(void) {
    struct usbaudio_request r = usbaudio_set_rate(0x01, 48000);
    uint32_t carry = 0, total = 0, most = 0, least = 99;
    KTEST_CHECK(r.type == 0x22 && r.request == 1 && r.value == 0x0100 && r.index == 1 && r.length == 3);
    KTEST_CHECK(r.data[0] == 0x80 && r.data[1] == 0xbb && r.data[2] == 0x00);
    for (uint32_t ms = 0; ms < 1000; ms++) {
        uint32_t n = usbaudio_packet_frames(44100, &carry);
        total += n;
        most = n > most ? n : most;
        least = n < least ? n : least;
    }
    KTEST_CHECK(total == 44100 && least == 44 && most == 45 && carry == 0);
    carry = 0;
    KTEST_CHECK(usbaudio_packet_frames(48000, &carry) == 48 && carry == 0);
}

/* A real device: what is recorded comes through a selector between a
 * microphone, a line input and another, and the stream is linked to the
 * terminal behind it. */
static void test_the_way_to_a_microphone(void) {
    struct usbaudio_control c[USBAUDIO_CONTROLS];
    struct usbaudio_stream s;
    uint8_t interface = 99;
    KTEST_CHECK(usbaudio_find(CMEDIA_CONFIGURATION, sizeof CMEDIA_CONFIGURATION, true, &s) == KERR_OK);
    KTEST_CHECK(s.interface == 3 && s.endpoint == 0x82 && s.terminal == 17);
    KTEST_CHECK(usbaudio_capture_controls(CMEDIA_CONFIGURATION, sizeof CMEDIA_CONFIGURATION, s.terminal, &interface, c) == 1u);
    KTEST_CHECK(interface == 0 && c[0].kind == USBAUDIO_SELECTOR && c[0].unit == 16 && c[0].pin == 1); /* its first input is the microphone */
    /* The playing side's terminal has a feature unit before it: found, with its mute and volume. */
    KTEST_CHECK(usbaudio_capture_controls(CMEDIA_CONFIGURATION, sizeof CMEDIA_CONFIGURATION, 3, &interface, c) == 1u);
    KTEST_CHECK(c[0].kind == USBAUDIO_FEATURE && c[0].unit == 2 && c[0].mute && !c[0].volume);
    KTEST_CHECK(usbaudio_capture_controls(CMEDIA_CONFIGURATION, sizeof CMEDIA_CONFIGURATION, 200, &interface, c) == 0u);
    for (uint32_t len = 0; len < 160u; len += 7u) {
        KTEST_CHECK(usbaudio_capture_controls(CMEDIA_CONFIGURATION, len, 17, &interface, c) <= USBAUDIO_CONTROLS); /* any cut: no read past it */
    }
}

static void test_a_devices_name(void) {
    static const uint8_t named[] = {22, 3, 'S', 0, 'B', 0, ' ', 0, 'X', 0, '-', 0, 'F', 0, 'i', 0, ' ', 0, 0xe9, 0, ' ', 0};
    static const uint8_t blank[] = {6, 3, ' ', 0, ' ', 0};
    uint8_t lying[sizeof named];
    char name[USBAUDIO_NAME];
    static const uint8_t padded[] = {16, 3, 'U', 0, 'S', 0, 'B', 0, 0, 0, 0, 0, 'x', 0, 0, 0};
    static const uint8_t inside[] = {12, 3, 'a', 0, 0xe9, 0, 'b', 0, 0xe9, 0, ' ', 0};
    KTEST_CHECK(usbaudio_name(named, sizeof named, name) && strcmp(name, "SB X-Fi") == 0); /* what cannot be shown at the end is cut */
    KTEST_CHECK(usbaudio_name(padded, sizeof padded, name) && strcmp(name, "USB") == 0);     /* zeros end the name */
    KTEST_CHECK(usbaudio_name(inside, sizeof inside, name) && strcmp(name, "a?b") == 0);     /* inside it, a '?' */
    KTEST_CHECK(!usbaudio_name(blank, sizeof blank, name) && name[0] == '\0');
    KTEST_CHECK(!usbaudio_name(named, 3, name) && !usbaudio_name((const uint8_t *)"\x04\x02\x41\x00", 4, name)); /* too short; not a string */
    memcpy(lying, named, sizeof lying);
    lying[0] = 250; /* says it is longer than what came: read only as far as that */
    KTEST_CHECK(usbaudio_name(lying, sizeof lying, name) && strcmp(name, "SB X-Fi") == 0);
}

int main(void) {
    KTEST_RUN(test_a_devices_name);
    KTEST_RUN(test_the_way_to_a_microphone);
    KTEST_RUN(test_the_playback_stream_is_found);
    KTEST_RUN(test_the_recording_stream_passes_the_setting_that_does_not_fit);
    KTEST_RUN(test_a_one_channel_microphone_is_taken);
    KTEST_RUN(test_a_feedback_endpoint_is_no_microphone);
    KTEST_RUN(test_what_is_not_a_sound_device_has_none);
    KTEST_RUN(test_lying_lengths_are_not_followed);
    KTEST_RUN(test_the_rate_request_and_the_packets);
    return ktest_failures();
}
