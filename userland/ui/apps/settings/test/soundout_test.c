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

static void test_hostile_kernel_text(void) {
    struct soundout o[SOUNDOUT_MAX];
    CHECK(soundout_list("device: /etc/passwd\ndevice: /dev/pcm12\ndevice: \ndevice: /dev/pcm1", o, SOUNDOUT_MAX) == 2u);
    CHECK(strcmp(o[1].name, "USB sound device") == 0);
    CHECK(soundout_list("device: /dev/pcm1\nids: 0123456789abcdef0123456789\n", o, SOUNDOUT_MAX) == 2u);
    CHECK(strcmp(o[1].name, "USB sound device") == 0);
}

static void test_the_choice(void) {
    char d[SOUNDOUT_DEVICE], conf[512];
    soundout_chosen("SOUNDD_ARGS=\"-x -D\"\n", d);
    CHECK(strcmp(d, "/dev/pcm0") == 0);
    soundout_chosen("SOUNDD_ARGS=\"-x -D -d /dev/pcm1\"\n", d);
    CHECK(strcmp(d, "/dev/pcm1") == 0);
    soundout_chosen("SOUNDD_ARGS=\"-x -D -d /dev/sda\"\n", d);
    CHECK(strcmp(d, "/dev/pcm0") == 0);
    soundout_chosen(NULL, d);
    CHECK(strcmp(d, "/dev/pcm0") == 0);
    CHECK(soundout_conf("/dev/pcm2", conf, sizeof conf) && strstr(conf, "SOUNDD_ARGS=\"-x -D -d /dev/pcm2\"\n") != NULL);
    soundout_chosen(conf, d);
    CHECK(strcmp(d, "/dev/pcm2") == 0);
    CHECK(soundout_conf("/dev/pcm0", conf, sizeof conf) && strstr(conf, "SOUNDD_ARGS=\"-x -D\"\n") != NULL);
    CHECK(!soundout_conf("/dev/pcm1\"; reboot; \"", conf, sizeof conf));
    CHECK(!soundout_conf("/dev/pcm1", conf, 8u));
    CHECK(!soundout_is_device(NULL) && !soundout_is_device("/dev/pcm") && soundout_is_device("/dev/pcm9"));
}

int main(void) {
    test_the_list();
    test_hostile_kernel_text();
    test_the_choice();
    printf(failures == 0 ? "PASS\n" : "FAIL: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
