/* usbin: the microphones in the kernel's list, and the one a person chose, by its ids. */
#include "usbin.h"

#include <string.h>

#include "check.h"

static const char LIST[] = "present: yes\ndevices: 3\n"
                           "device: /dev/mic1\nids: 046d:085c\nname: C922 Pro Stream Webcam\nendpoint: 82\n"
                           "device: /dev/pcm2\nids: 041e:3232\nname: USB Sound Blaster HD\n"
                           "device: /dev/mic2\nids: 041e:3232\nname: USB Sound Blaster HD\n"
                           "device: /dev/pcm3\nids: 0d8c:0012\nname: -\n"
                           "device: /dev/mic3\nids: 0d8c:0012\nname: -\n";

int main(void) {
    struct usbin in[USBIN_MAX];
    char text[32];
    uint32_t n = usbin_list(LIST, in, USBIN_MAX);
    CHECK(n == 3u); /* the outputs are not inputs */
    CHECK(strcmp(in[0].device, "/dev/mic1") == 0 && strcmp(in[0].name, "C922 Pro Stream Webcam") == 0);
    CHECK(strcmp(in[1].ids, "041e:3232") == 0 && strcmp(in[2].name, "USB microphone (0d8c:0012)") == 0);
    CHECK(usbin_chosen(in, n, "041e:3232\n") == 1u && usbin_chosen(in, n, "0d8c:0012") == 2u);
    CHECK(usbin_chosen(in, n, "ffff:ffff\n") == 0u && usbin_chosen(in, n, NULL) == 0u && usbin_chosen(in, n, "\n") == 0u);
    CHECK(usbin_chosen(in, n, "041e:323\n") == 0u); /* a part of the ids is not the ids */
    CHECK(usbin_choice(&in[2], text, sizeof text) && strcmp(text, "0d8c:0012\n") == 0);
    CHECK(usbin_chosen(in, n, text) == 2u);
    CHECK(!usbin_choice(&in[2], text, 4u));
    CHECK(usbin_list(NULL, in, USBIN_MAX) == 0u && usbin_list(LIST, in, 2u) == 2u);
    CHECK(usbin_list("device: /dev/mic12\ndevice: /etc/passwd\ndevice: /dev/mic4\nids: x\"; reboot\n", in, USBIN_MAX) == 1u);
    CHECK(in[0].ids[0] == '\0' && strcmp(in[0].name, "USB microphone") == 0 && !usbin_choice(&in[0], text, sizeof text));
    return check_failures == 0 ? 0 : 1;
}
