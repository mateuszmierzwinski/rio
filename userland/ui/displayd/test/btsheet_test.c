/* btsheet_test — the Bluetooth sheet: the status file read, what a place means, the command a press gives. */
#include <string.h>

#include "btsheet.h"
#include "check.h"

static const char STATUS[] = "present 1\nenabled 1\naddress 00:e0:4c:00:00:01\nnote Mouse answered: 2 service(s).\n"
                             "device a1:b2:c3:d4:e5:f6 1 962 -55 0 MX Anywhere 2S\n"
                             "device 11:22:33:44:55:66 0 0 -70 1 Headphones\n";

static void test_the_status_is_read(void) {
    struct btstatus s;
    CHECK(btstatus_parse(STATUS, &s) && s.present && s.enabled && s.count == 2);
    CHECK(strcmp(s.address, "00:e0:4c:00:00:01") == 0 && strcmp(s.note, "Mouse answered: 2 service(s).") == 0);
    CHECK(strcmp(s.device[0].address, "a1:b2:c3:d4:e5:f6") == 0 && strcmp(s.device[0].name, "MX Anywhere 2S") == 0 && !s.device[0].connected);
    CHECK(strcmp(s.device[1].name, "Headphones") == 0 && s.device[1].connected);
    CHECK(btstatus_parse("present 1\nenabled 1\ndevice a1:b2:c3:d4:e5:f6 1 0 -50 2 Mouse\n", &s) && s.device[0].paired && !s.device[0].connected);
    CHECK(btstatus_parse("present 1\nenabled 1\ndevice a1:b2:c3:d4:e5:f6 1 0 -50 3 Mouse\n", &s) && s.device[0].paired && s.device[0].connected);
    (void)btstatus_parse(STATUS, &s);
    CHECK(!btstatus_parse("present 0\nenabled 0\naddress 00:00:00:00:00:00\n", &s) && !s.present && s.count == 0);
    CHECK(!btstatus_parse(NULL, &s) && !btstatus_parse("", &s) && s.count == 0);
}

/* A file that is not what the service writes: nothing of it is believed, nothing overflows. */
static void test_a_file_that_lies(void) {
    static char big[20000];
    struct btstatus s;
    size_t at = 0;
    CHECK(btstatus_parse("present 1\ndevice a1:b2:c3:d4:e5:f6 1 962 -55 0\n", &s) && s.count == 0);     /* no name */
    CHECK(btstatus_parse("present 1\ndevice a1:b2:c3:d4:e5:zz 1 0 0 0 x\n", &s) && s.count == 0);       /* no address */
    CHECK(btstatus_parse("present 1\ndevice a1:b2:c3:d4:e5:f6 one 0 0 0 x\n", &s) && s.count == 0);     /* no numbers */
    CHECK(btstatus_parse("present 1\ndevice a1:b2:c3:d4:e5:f6:77 1 0 0 0 x\n", &s) && s.count == 0);    /* an address too long */
    CHECK(!btstatus_parse("present 11\npresent yes\nenabled 1x\n", &s) && !s.enabled);
    CHECK(btstatus_parse("present 1\naddress short\nnote \n", &s) && s.address[0] == '\0' && s.note[0] == '\0');
    at = (size_t)snprintf(big, sizeof big, "present 1\nenabled 1\n");
    for (int i = 0; i < 100; i++) { /* a hundred devices: the first eight are kept */
        at += (size_t)snprintf(big + at, sizeof big - at, "device a1:b2:c3:d4:e5:%02x 0 0 -50 0 device %d\n", i, i);
    }
    CHECK(btstatus_parse(big, &s) && s.count == BTSTATUS_DEVICES && strcmp(s.device[7].name, "device 7") == 0);
    memset(big, 'x', sizeof big - 1u); /* one endless line */
    CHECK(!btstatus_parse(big, &s) && s.count == 0);
    snprintf(big, sizeof big, "present 1\nenabled 1\ndevice a1:b2:c3:d4:e5:f6 0 0 0 0 %0120d\n", 7); /* a name longer than its room */
    CHECK(btstatus_parse(big, &s) && s.count == 1 && strlen(s.device[0].name) == BTSTATUS_NAME - 1u);
}

static void test_places_and_commands(void) {
    struct btstatus s;
    char cmd[BTSHEET_COMMAND];
    uint32_t index = 99;
    (void)btstatus_parse(STATUS, &s);
    CHECK(btsheet_part_at(&s, 100, 10, &index) == BTSHEET_SWITCH && btsheet_command(&s, BTSHEET_SWITCH, 0, cmd) && strcmp(cmd, "disable\n") == 0);
    CHECK(btsheet_part_at(&s, 100, 85, &index) == BTSHEET_DEVICE && index == 0);
    CHECK(btsheet_part_at(&s, 100, 85 + 30, &index) == BTSHEET_DEVICE && index == 1);
    CHECK(btsheet_command(&s, BTSHEET_DEVICE, 1, cmd) && strcmp(cmd, "connect 11:22:33:44:55:66\n") == 0);
    CHECK(btsheet_part_at(&s, 100, 85 + 60, &index) == BTSHEET_NOTHING && btsheet_part_at(&s, 100, 55, &index) == BTSHEET_NOTHING);
    CHECK(btsheet_part_at(&s, -1, 10, &index) == BTSHEET_NOTHING && btsheet_part_at(&s, BTSHEET_WIDTH, 10, &index) == BTSHEET_NOTHING);
    CHECK(!btsheet_command(&s, BTSHEET_DEVICE, 2, cmd) && cmd[0] == '\0' && !btsheet_command(&s, BTSHEET_NOTHING, 0, cmd));
    s.enabled = false; /* off: the switch turns it on, and the devices are not there to press */
    CHECK(btsheet_command(&s, BTSHEET_SWITCH, 0, cmd) && strcmp(cmd, "enable\n") == 0);
    CHECK(btsheet_part_at(&s, 100, 85, &index) == BTSHEET_NOTHING && !btsheet_command(&s, BTSHEET_DEVICE, 0, cmd));
    s.present = false;
    CHECK(!btsheet_command(&s, BTSHEET_SWITCH, 0, cmd));
}

/* The sheet grows with its list and its note, and its picture stays inside its surface. */
static void test_the_height_and_the_picture(void) {
    static uint32_t px[BTSHEET_WIDTH * 400 + 2];
    struct btstatus s, off;
    struct canvas c = {.px = px + 1, .width = BTSHEET_WIDTH, .stride = BTSHEET_WIDTH};
    (void)btstatus_parse(STATUS, &s);
    (void)btstatus_parse("present 1\nenabled 0\n", &off);
    CHECK(btsheet_height(&s) == btsheet_height(&off) + 30 + 30); /* a second device and a note */
    CHECK(btsheet_height(&s) <= 400);
    c.height = btsheet_height(&s);
    px[0] = px[BTSHEET_WIDTH * c.height + 1] = 0x12345678u;
    btsheet_draw(&c, NULL, &s, BTSHEET_DEVICE, 1);
    btsheet_draw(&c, NULL, &off, BTSHEET_NOTHING, 0);
    CHECK(px[0] == 0x12345678u && px[BTSHEET_WIDTH * c.height + 1] == 0x12345678u);
}

int main(void) {
    RUN(test_the_status_is_read);
    RUN(test_a_file_that_lies);
    RUN(test_places_and_commands);
    RUN(test_the_height_and_the_picture);
    return check_failures != 0;
}
