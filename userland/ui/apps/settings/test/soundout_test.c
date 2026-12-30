/* soundout: the outputs listed from the kernel's text, the choice read from and written to soundd's options. */
#include "soundout.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #c);      \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static const char two_devices[] = "present: yes\ndevices: 2\ndevice: /dev/pcm1\nids: 041e:3232\nplayback_endpoint: 01\n"
                                  "device: /dev/pcm2\nids: 0d8c:0012\nplaying: no\n";

static void test_the_list(void) {
    struct soundout o[SOUNDOUT_MAX];
    CHECK(soundout_list(two_devices, o, SOUNDOUT_MAX) == 3u);
    CHECK(strcmp(o[0].device, "/dev/pcm0") == 0 && strcmp(o[0].name, "Headphone jack") == 0);
    CHECK(strcmp(o[1].device, "/dev/pcm1") == 0 && strcmp(o[1].name, "USB sound device (041e:3232)") == 0);
    CHECK(strcmp(o[2].device, "/dev/pcm2") == 0);
    CHECK(soundout_list(NULL, o, SOUNDOUT_MAX) == 1u);
    CHECK(soundout_list("present: no\n", o, SOUNDOUT_MAX) == 1u);
    CHECK(soundout_list(two_devices, o, 2u) == 2u);
    CHECK(soundout_list(two_devices, o, 0u) == 0u);
}

static void test_a_device_that_names_itself(void) {
    struct soundout o[SOUNDOUT_MAX];
    CHECK(soundout_list("device: /dev/pcm2\nids: 041e:3232\nname: SB X-Fi Surround 5.1 Pro\nendpoint: 01\n"
                        "device: /dev/pcm3\nids: 0d8c:0012\nname: -\n", o, SOUNDOUT_MAX) == 3u);
    CHECK(strcmp(o[1].name, "SB X-Fi Surround 5.1 Pro") == 0);
    CHECK(strcmp(o[2].name, "USB sound device (0d8c:0012)") == 0); /* no name of its own */
}

static void test_hostile_kernel_text(void) {
    struct soundout o[SOUNDOUT_MAX];
    CHECK(soundout_list("device: /etc/passwd\ndevice: /dev/pcm12\ndevice: \ndevice: /dev/pcm1", o, SOUNDOUT_MAX) == 2u);
    CHECK(strcmp(o[1].name, "USB sound device") == 0);
    CHECK(soundout_list("device: /dev/pcm1\nids: 0123456789abcdef0123456789\n", o, SOUNDOUT_MAX) == 2u);
    CHECK(strcmp(o[1].name, "USB sound device") == 0);
}

static void test_the_choice(void) {
    struct soundout o[SOUNDOUT_MAX];
    char conf[512];
    uint32_t n = soundout_list(two_devices, o, SOUNDOUT_MAX);
    CHECK(soundout_chosen("SOUNDD_ARGS=\"-x -D\"\n", o, n) == 0u);
    CHECK(soundout_chosen("SOUNDD_ARGS=\"-x -D -d /dev/pcm1\"\n", o, n) == 1u);
    CHECK(soundout_chosen("SOUNDD_ARGS=\"-x -D -d /dev/sda\"\n", o, n) == 0u);
    CHECK(soundout_chosen(NULL, o, n) == 0u);
    /* By its ids: the headset stays chosen whatever number it has. */
    CHECK(soundout_conf(&o[2], conf, sizeof conf) && strstr(conf, "SOUNDD_ARGS=\"-x -D -u 0d8c:0012\"\n") != NULL);
    CHECK(soundout_chosen(conf, o, n) == 2u);
    CHECK(soundout_chosen(conf, o, 2u) == 0u); /* unplugged: the jack */
    CHECK(soundout_conf(&o[0], conf, sizeof conf) && strstr(conf, "SOUNDD_ARGS=\"-x -D\"\n") != NULL);
    snprintf(o[1].ids, sizeof o[1].ids, "%s", "x\";reboot"); /* ids that are none: the path instead */
    CHECK(soundout_conf(&o[1], conf, sizeof conf) && strstr(conf, "SOUNDD_ARGS=\"-x -D -d /dev/pcm1\"\n") != NULL);
    snprintf(o[1].device, sizeof o[1].device, "%s", "/dev/sda");
    CHECK(!soundout_conf(&o[1], conf, sizeof conf));
    CHECK(!soundout_conf(&o[0], conf, 8u));
    CHECK(!soundout_is_device(NULL) && !soundout_is_device("/dev/pcm") && soundout_is_device("/dev/pcm9"));
}

int main(void) {
    test_the_list();
    test_a_device_that_names_itself();
    test_hostile_kernel_text();
    test_the_choice();
    printf(failures == 0 ? "PASS\n" : "FAIL: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
