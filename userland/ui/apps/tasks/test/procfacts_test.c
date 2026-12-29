/* procfacts: the board's own /proc text (samples taken 2026-12-28) parsed, and text in another
 * shape skipped. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "procfacts.h"

static int failures;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static const char NETDEV[] =
    "Inter-|   Receive                                                |  Transmit\n"
    " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
    "    lo:      168       2    0    0    0     0          0         0      168       2    0    0    0     0       0          0\n"
    "  eth0:  8481791    8345    1   61    0     0          0         0   686655    8123    0    0    0     0       0          0\n";

static void test_interfaces(void) {
    struct procfacts_interface i[4];
    CHECK(procfacts_interfaces(NETDEV, i, 4) == 2);
    CHECK(strcmp(i[0].name, "lo") == 0 && i[0].rx_bytes == 168 && i[0].tx_packets == 2);
    CHECK(strcmp(i[1].name, "eth0") == 0 && i[1].rx_bytes == 8481791 && i[1].rx_packets == 8345);
    CHECK(i[1].rx_errors == 1 && i[1].rx_dropped == 61 && i[1].tx_bytes == 686655 && i[1].tx_packets == 8123);
    CHECK(procfacts_interfaces(NETDEV, i, 1) == 1);
    CHECK(procfacts_interfaces("", i, 4) == 0 && procfacts_interfaces("eth0: 1 2 3\n", i, 4) == 0);
}

static const char TCP[] =
    "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
    "   0: 1456A8C0:0016 7756A8C0:8324 01 00000000:00000000 00:00000000 00000000     0        0 313 1 0000000000000000\n"
    "   1: 00000000:0016 00000000:0000 0A 00000000:00000000 00:00000000 00000000  1000        0 11 1 0000000000000000\n"
    "   2: garbage\n";
static const char UDP[] =
    "   sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode ref pointer drops\n"
    "    0: 00000000:0007 00000000:0000 07 00000000:00000000 00:00000000 00000000     0        0 0 2 0000000000000000 0\n";

static void test_sockets(void) {
    struct procfacts_socket s[4];
    CHECK(procfacts_sockets(TCP, true, s, 4) == 2);
    CHECK(strcmp(s[0].local, "192.168.86.20:22") == 0 && strcmp(s[0].remote, "192.168.86.119:33572") == 0);
    CHECK(strcmp(s[0].state, "ESTABLISHED") == 0 && s[0].uid == 0);
    CHECK(strcmp(s[1].local, "0.0.0.0:22") == 0 && strcmp(s[1].state, "LISTEN") == 0 && s[1].uid == 1000);
    CHECK(procfacts_sockets(UDP, false, s, 4) == 1);
    CHECK(strcmp(s[0].local, "0.0.0.0:7") == 0 && s[0].state[0] == '\0');
    CHECK(procfacts_sockets(TCP, true, s, 1) == 1);
}

static void test_meminfo(void) {
    static const char MEMINFO[] = "MemTotal:        8388608 kB\nSwapTotal:             0 kB\nAreas:            298928 kB\n";
    uint64_t kb = 7;
    CHECK(procfacts_meminfo(MEMINFO, "Areas", &kb) && kb == 298928);
    CHECK(procfacts_meminfo(MEMINFO, "SwapTotal", &kb) && kb == 0);
    CHECK(procfacts_meminfo(MEMINFO, "MemTotal", &kb) && kb == 8388608);
    CHECK(!procfacts_meminfo(MEMINFO, "Mem", &kb) && !procfacts_meminfo(MEMINFO, "Slab", &kb));
}

static void test_volumes(void) {
    struct procfacts_volume v[4];
    CHECK(procfacts_volumes("nvme0n1p1 vfat BOOT 029E-0331 536870912 /boot rw,boot\n"
                            "nvme0n1p2 xfs ROOT b3e505b9-a5ac-42d8-8154-957c967f35fd 68719476736 / rw,root\n"
                            "nvme0n1p3 unknown - - 58777927680 - -\nhalf a line\n",
                            v, 4) == 3);
    CHECK(strcmp(v[0].device, "nvme0n1p1") == 0 && strcmp(v[0].type, "vfat") == 0 && strcmp(v[0].label, "BOOT") == 0);
    CHECK(v[0].bytes == 536870912ull && strcmp(v[0].at, "/boot") == 0);
    CHECK(strcmp(v[1].at, "/") == 0 && v[1].bytes == 68719476736ull);
    CHECK(v[2].at[0] == '\0' && v[2].label[0] == '\0' && v[2].bytes == 58777927680ull);
}

static void test_cpu(void) {
    char name[32] = "?";
    uint32_t count = 0;
    CHECK(procfacts_cpu("processor\t: 0\nhart\t\t: 1\nisa\t\t: rv64imafdc\nmmu\t\t: sv39\nuarch\t\t: sifive,u74-mc\n\n"
                        "processor\t: 1\nhart\t\t: 2\nisa\t\t: rv64imafdc\nuarch\t\t: sifive,u74-mc\n",
                        name, sizeof name, &count));
    CHECK(count == 2 && strcmp(name, "sifive,u74-mc") == 0);
    CHECK(procfacts_cpu("processor\t: 0\nisa\t\t: rv64gc\n", name, sizeof name, &count) && strcmp(name, "rv64gc") == 0);
    CHECK(!procfacts_cpu("model name : none\n", name, sizeof name, &count));
}

static void test_sensors(void) {
    struct procfacts_sensor s[4];
    CHECK(procfacts_sensors("soc 53595 47971 54871 SoC die (starfive,jh7110-temp)\n"
                            "nvme0 41850 39850 44850 NVMe drive, composite (Some Model 1TB)\n"
                            "nvme0.1 -1500 -1500 -1500 NVMe drive, sensor 1\nbroken 12 x\n",
                            s, 4) == 3);
    CHECK(strcmp(s[0].name, "soc") == 0 && s[0].now == 53595 && s[0].lowest == 47971 && s[0].highest == 54871);
    CHECK(strcmp(s[0].what, "SoC die (starfive,jh7110-temp)") == 0);
    CHECK(strcmp(s[1].what, "NVMe drive, composite (Some Model 1TB)") == 0 && s[1].now == 41850);
    CHECK(strcmp(s[2].name, "nvme0.1") == 0 && s[2].now == -1500);
    CHECK(procfacts_sensors("", s, 4) == 0);
}

static void test_windows(void) {
    struct procfacts_window w[4];
    CHECK(procfacts_windows("7 412 Terminal\n9 0 Files: /root\nnot a line\n0 5 no number\n12 88 \n", w, 4) == 3);
    CHECK(w[0].number == 7 && w[0].pid == 412 && strcmp(w[0].title, "Terminal") == 0);
    CHECK(w[1].number == 9 && w[1].pid == 0 && strcmp(w[1].title, "Files: /root") == 0);
    CHECK(w[2].number == 12 && w[2].title[0] == '\0');
    CHECK(procfacts_windows("", w, 4) == 0);
}

int main(void) {
    test_windows();
    test_sensors();
    test_interfaces();
    test_sockets();
    test_meminfo();
    test_volumes();
    test_cpu();
    printf("%s\n", failures == 0 ? "ok" : "FAILED");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
