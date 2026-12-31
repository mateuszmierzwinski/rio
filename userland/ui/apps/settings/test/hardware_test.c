/* The Hardware view's list (hardware.h), made of a board's own files. */
#include <stdio.h>
#include <string.h>

#include "hardware.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static const struct hw_sources board = {
    .cpuinfo = "processor\t: 0\nhart\t\t: 1\nisa\t\t: rv64imafdc_zicntr\nmmu\t\t: sv39\nuarch\t\t: sifive,u74-mc\n\n"
               "processor\t: 1\nhart\t\t: 2\nisa\t\t: rv64imafdc_zicntr\nuarch\t\t: sifive,u74-mc\n",
    .meminfo = "MemTotal:        8388608 kB\nMemFree:         7623260 kB\n",
    .display = "state: up\noutput: hdmi\nmode: 1280x720\n",
    .disks = "disk nvme0n1 nvme 128035676160 512 gpt system TS128GMTE110S\n"
             "part nvme0n1p1 nvme0n1 2048 1048576 vfat mounted,boot,protected /boot BOOT\n"
             "disk sda usb 60022480896 512 dos removable\n",
    .netdev = "Inter-|   Receive |  Transmit\n face |bytes packets|bytes packets\n    lo:  168 2 0\n  eth0: 4355514 26924\n"
              "  eth1: 6588 34\n wlan0: 10 1\n",
    .usb = "0 port 1 2109:3431 high hub\n2 port 1.2 2550:8761 full wireless\n4 port 1.3.1 a69c:8801 high wireless, its maker's own\n"
           "5 port 2 0718:7722 super\n",
    .sensors = "soc 53943 49942 54059 SoC die (starfive,jh7110-temp)\nnvme0 50850 50850 50850 NVMe drive, composite (TS128GMTE110S)\n",
    .devices = "area bluetooth console dri fb0 gpio hid i2c-0 i2c-5 jpeg-decoder null pcm0 pwmchip0 rio-gpu rio-gpu-log "
               "spidev0.0 video-decoder wifi zero",
};

static bool has(const struct hw_line *lines, uint32_t n, const char *text, bool heading) {
    for (uint32_t i = 0; i < n; i++) {
        if (strcmp(lines[i].text, text) == 0 && lines[i].heading == heading) {
            return true;
        }
    }
    return false;
}

static void test_a_boards_list(void) {
    static struct hw_line lines[HW_LINES];
    uint32_t n = hardware_list(&board, lines);
    CHECK(lines[0].heading && strcmp(lines[0].text, "Processor") == 0);
    CHECK(has(lines, n, "2 x sifive,u74-mc (rv64imafdc_zicntr)", false) && has(lines, n, "8192 MB of memory", false));
    CHECK(has(lines, n, "Display output: hdmi, 1280x720", false) && has(lines, n, "Graphics processor (PowerVR BXE-4-32)", false));
    CHECK(has(lines, n, "nvme0n1: TS128GMTE110S, 128 GB (nvme)", false) && has(lines, n, "sda: disk, 60 GB (usb)", false));
    CHECK(has(lines, n, "eth1: Ethernet (JH7110 GMAC)", false) && has(lines, n, "wlan0: Wi-Fi", false));
    CHECK(!has(lines, n, "lo: Ethernet (JH7110 GMAC)", false) && has(lines, n, "Bluetooth", false));
    CHECK(has(lines, n, "2109:3431  hub, high speed, port 1", false));
    CHECK(has(lines, n, "a69c:8801  wireless, its maker's own, high speed, port 1.3.1", false));
    CHECK(has(lines, n, "0718:7722  device, super speed, port 2", false));
    CHECK(has(lines, n, "GPIO: the 40-pin header's pins", false) && has(lines, n, "I2C bus 5 (the board's power chip)", false));
    CHECK(!has(lines, n, "I2C bus 2 (camera connector)", false) && has(lines, n, "SoC die (starfive,jh7110-temp): 53.9 C", false));
    CHECK(has(lines, n, "USB", true) && has(lines, n, "Sensors", true) && has(lines, n, "Ports and buses", true));
    CHECK(hardware_count(lines, n) == n - 8u);
}

static void test_nothing_known_lists_nothing(void) {
    static struct hw_line lines[HW_LINES];
    struct hw_sources none = {"", "", "", "", "", "", "", ""};
    CHECK(hardware_list(&none, lines) == 0 && hardware_count(lines, 0) == 0);
}

static void test_a_device_name_is_matched_whole(void) {
    static struct hw_line lines[HW_LINES];
    struct hw_sources s = {"", "", "", "", "", "", "", "rio-gpu-log gpio-old xgpio"};
    CHECK(hardware_list(&s, lines) == 0);
}

static void test_more_than_fits_is_cut_not_overrun(void) {
    static struct hw_line lines[HW_LINES + 1];
    static char usb[HW_LINES * 2 * 40];
    struct hw_sources s = {"", "", "", "", "", usb, "", ""};
    size_t at = 0;
    for (uint32_t i = 0; i < HW_LINES * 2; i++) {
        at += (size_t)snprintf(usb + at, sizeof usb - at, "%u port %u 1234:5678 high hub\n", i, i);
    }
    memset(&lines[HW_LINES], 0x5a, sizeof lines[0]);
    CHECK(hardware_list(&s, lines) == HW_LINES && (unsigned char)lines[HW_LINES].text[0] == 0x5a);
}

int main(void) {
    test_a_boards_list();
    test_nothing_known_lists_nothing();
    test_a_device_name_is_matched_whole();
    test_more_than_fits_is_cut_not_overrun();
    if (failures == 0) {
        printf("hardware_test: ok\n");
    }
    return failures == 0 ? 0 : 1;
}
