/* The panel's meters (sysmeter.h): what each /proc file says, and what is refused. */
#include "sysmeter.h"

#include <string.h>

#include "check.h"

static void test_cpu(void) {
    uint64_t busy = 0, total = 0;
    CHECK(sysmeter_parse_cpu("cpu  518 0 8075 176320 0 0 0 0 0 0\ncpu0 146 0", &busy, &total));
    CHECK(total == 518u + 8075u + 176320u && busy == 518u + 8075u);
    CHECK(sysmeter_parse_cpu("cpu  10 20 30 40 5 6 7 8\n", &busy, &total) && total == 126u && busy == 81u);
    CHECK(!sysmeter_parse_cpu("cpu0 1 2 3 4\n", &busy, &total));
    CHECK(!sysmeter_parse_cpu("cpu  1 2\n", &busy, &total));
    CHECK(!sysmeter_parse_cpu("", &busy, &total));
}

static void test_memory(void) {
    uint32_t p = 99;
    CHECK(sysmeter_parse_memory("MemTotal:  8388608 kB\nMemFree: 1 kB\nMemAvailable:  6291456 kB\n", &p) && p == 25u);
    CHECK(!sysmeter_parse_memory("MemTotal: 0 kB\nMemAvailable: 0 kB\n", &p));
    CHECK(!sysmeter_parse_memory("MemTotal: 10 kB\nMemAvailable: 20 kB\n", &p)); /* more free than there is */
    CHECK(!sysmeter_parse_memory("MemTotal: 10 kB\n", &p));
    CHECK(!sysmeter_parse_memory("MemTotal: kB\nMemAvailable: 1 kB\n", &p));
}

static void test_network(void) {
    static const char dev[] =
        "Inter-|   Receive                                                |  Transmit\n"
        " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets\n"
        "    lo:      336       4    0    0    0     0          0         0      336       4    0    0    0     0       0          0\n"
        "  eth0:   838347    2673    0  138    0     0          0         0   507413    3311    0    0    0     0       0          0\n";
    uint64_t bytes = 0;
    CHECK(sysmeter_parse_network(dev, &bytes) && bytes == 838347u + 507413u);
    CHECK(!sysmeter_parse_network("Inter-| Receive\n face |bytes\n", &bytes));
    CHECK(!sysmeter_parse_network("", &bytes));
}

static void test_temperature(void) {
    int32_t m = 0;
    CHECK(sysmeter_parse_temperature("temp_millidegrees: 48087\ntemp_celsius: 48.087\n", &m) && m == 48087);
    CHECK(!sysmeter_parse_temperature("temp_celsius: 48.087\n", &m));
    CHECK(!sysmeter_parse_temperature("temp_millidegrees: 999999\n", &m)); /* not a reading */
}

static void test_sound(void) {
    bool on = false;
    const char *two = "core.servers.audio.playback 1048576 bytes, 3 attaches, 1 mapped: rw=/sbin/soundd (measured)\n"
                      "core.servers.display.input 12288 bytes, 28 attaches, 2 mapped: rw=/sbin/displayd\n";
    CHECK(sysmeter_parse_sound(two, &on) && on);
    CHECK(sysmeter_parse_sound("core.servers.audio.playback 1048576 bytes, 0 attaches, 0 mapped: rw=/sbin/soundd\n", &on) && !on);
    CHECK(sysmeter_parse_sound("x 1 bytes, 1 attaches, 1 mapped:\ncore.servers.audio.playback 9 bytes, 12 attaches, 12 mapped", &on) && on);
    on = true;
    CHECK(!sysmeter_parse_sound("core.servers.display.input 12288 bytes, 28 attaches, 2 mapped\n", &on)); /* no such area */
    CHECK(!sysmeter_parse_sound("", &on) && !sysmeter_parse_sound("core.servers.audio.playback \nother 1 mapped\n", &on));
    CHECK(!sysmeter_parse_sound("not.core.servers.audio.playback 1 bytes, 1 mapped\n", &on)); /* inside another name */
    CHECK(!sysmeter_parse_sound("core.servers.audio.playback x mapped\n", &on));
}

/* On the host the files are Linux's: a sample labels the meters and fills RAM. */
static void test_a_sample(void) {
    struct sysmeter m;
    struct panel_state st;
    memset(&st, 0xff, sizeof st);
    sysmeter_init(&m, &st);
    CHECK(strcmp(st.meter[0].label, "CPU") == 0 && strcmp(st.meter[3].label, "Temp") == 0);
    CHECK(st.meter[1].bar[PANEL_METER_BARS - 1u] == 0);
    sysmeter_sample(&m, &st, 1.0);
    sysmeter_sample(&m, &st, 2.0);
    CHECK(st.meter[1].bar[PANEL_METER_BARS - 1u] > 0 && st.meter[1].bar[PANEL_METER_BARS - 1u] <= 100);
    CHECK(st.meter[0].bar[PANEL_METER_BARS - 1u] <= 100 && m.primed);
}

int main(void) {
    RUN(test_cpu);
    RUN(test_memory);
    RUN(test_network);
    RUN(test_temperature);
    RUN(test_sound);
    RUN(test_a_sample);
    return check_failures != 0;
}
