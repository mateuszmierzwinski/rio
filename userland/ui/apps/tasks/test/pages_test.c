/* pages: figures as text, a chart's past, and the tabs' tables. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pages.h"

static int failures;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            failures++;                                                       \
        }                                                                     \
    } while (0)
#define IS(got, want) CHECK(strcmp(got, want) == 0)

static struct pages_table table;
static struct sysarea_picture picture;

static void test_figures(void) {
    char t[32];
    pages_kilobytes(0, t);
    IS(t, "0 K");
    pages_kilobytes(999, t);
    IS(t, "999 K");
    pages_kilobytes(206180, t);
    IS(t, "206,180 K");
    pages_kilobytes(131715248, t);
    IS(t, "131,715,248 K");
    pages_bytes(0, t);
    IS(t, "0 B");
    pages_bytes(1023, t);
    IS(t, "1023 B");
    pages_bytes(1536, t);
    IS(t, "1.5 KiB");
    pages_bytes(480876954ull, t);
    IS(t, "458.6 MiB");
    pages_bytes(237189575475ull, t);
    IS(t, "220.9 GiB");
    pages_bytes(UINT64_MAX, t);
    IS(t, "16777216.0 TiB");
    pages_uptime(32317, t);
    IS(t, "08:58:37");
    pages_uptime(41u * 86400u + 32317u, t);
    IS(t, "41d 08:58:37");
    pages_degrees(53595, t);
    IS(t, "53.6 \u00b0C");
    pages_degrees(-1500, t);
    IS(t, "-1.5 \u00b0C");
}

static void test_names(void) {
    IS(pages_name(PAGE_APPLICATIONS), "Applications");
    IS(pages_name(PAGE_TEMPERATURES), "Temperatures");
    IS(pages_name(PAGE_PORTS), "Ports");
    IS(pages_name(PAGES), "");
}

static void test_history(void) {
    struct pages_history h = {0};
    CHECK(pages_history_peak(&h, 10) == 10);
    for (uint32_t i = 0; i < PAGES_HISTORY + 5u; i++) {
        pages_history_push(&h, (uint16_t)i);
    }
    CHECK(h.count == PAGES_HISTORY && h.value[0] == 5 && h.value[PAGES_HISTORY - 1u] == PAGES_HISTORY + 4u);
    CHECK(pages_history_peak(&h, 10) == PAGES_HISTORY + 4u && pages_history_peak(&h, 1000) == 1000);
}

static const char *a_user(uint32_t uid) {
    return uid == 0 ? "root" : NULL;
}

static void test_processes(void) {
    picture.nprocesses = 3;
    picture.process[0] = (struct sysarea_process){.pid = 1, .memory_kb = 2048, .name = "init"};
    picture.process[1] = (struct sysarea_process){.pid = 9, .uid = 1000, .fds = 12, .memory_kb = 206180, .cpu_permille = 7, .name = "firefox"};
    picture.process[2] = (struct sysarea_process){.pid = 4, .memory_kb = 9000, .name = "displayd"};
    pages_processes(&picture, a_user, (struct pages_sort){PAGES_BY_CPU, false}, &table);
    CHECK(table.columns == 6 && table.rows == 3);
    IS(table.column[0].title, "Process Name");
    CHECK(table.column[1].number && !table.column[0].number);
    IS(table.cell[0][0], "firefox"); /* the busiest */
    IS(table.cell[0][1], "9");
    IS(table.cell[0][2], "1000"); /* no name for this user */
    IS(table.cell[0][3], "12");
    IS(table.cell[0][4], "206,180 K");
    IS(table.cell[0][5], "0.7%");
    IS(table.cell[1][0], "displayd"); /* then the largest */
    IS(table.cell[1][2], "root");
    IS(table.cell[2][0], "init");
    CHECK(table.key[0] == 9 && table.key[2] == 1);
    pages_processes(&picture, NULL, (struct pages_sort){PAGES_BY_CPU, false}, &table);
    IS(table.cell[1][2], "0");
    CHECK(table.sorted == PAGES_BY_CPU && !table.sorted_reversed);
    { /* a press on a title sorts by it, a second the other way; a column there is none of is the CPU's */
        struct pages_sort sort = pages_sort_pressed((struct pages_sort){PAGES_BY_CPU, false}, 0);
        CHECK(sort.column == 0 && !sort.reversed);
        pages_processes(&picture, NULL, sort, &table);
        IS(table.cell[0][0], "displayd");
        IS(table.cell[2][0], "init");
        CHECK(table.sorted == 0);
        sort = pages_sort_pressed(sort, 0);
        pages_processes(&picture, NULL, sort, &table);
        IS(table.cell[0][0], "init");
        CHECK(sort.reversed && table.sorted_reversed);
        sort = pages_sort_pressed(sort, 0);
        CHECK(!sort.reversed);
        pages_processes(&picture, NULL, pages_sort_pressed(sort, 1), &table);
        IS(table.cell[0][1], "1"); /* pids upward */
        pages_processes(&picture, NULL, (struct pages_sort){4, false}, &table);
        IS(table.cell[0][0], "firefox"); /* the largest first */
        pages_processes(&picture, NULL, (struct pages_sort){4, true}, &table);
        IS(table.cell[0][0], "init");
        pages_processes(&picture, NULL, (struct pages_sort){3, false}, &table);
        IS(table.cell[0][0], "firefox"); /* the most files; the two with none: the larger first */
        IS(table.cell[1][0], "displayd");
        pages_processes(&picture, NULL, (struct pages_sort){99, false}, &table);
        CHECK(table.sorted == PAGES_BY_CPU);
    }
}

static void test_networking(void) {
    struct procfacts_interface nic[2] = {{.name = "lo", .rx_bytes = 168, .tx_bytes = 168},
                                         {.name = "eth0", .rx_bytes = 8481791, .tx_bytes = 686655}};
    struct pages_address address[2] = {{.ip = "127.0.0.1", .mac = "", .up = false},
                                       {.ip = "192.168.86.20", .mac = "6e:cf:39:00:b6:89", .up = true}};
    pages_networking(nic, address, 2, &table);
    CHECK(table.rows == 2 && table.columns == 6);
    IS(table.cell[0][0], "eth0"); /* those that are up first */
    IS(table.cell[0][1], "192.168.86.20");
    IS(table.cell[0][2], "6e:cf:39:00:b6:89");
    IS(table.cell[0][3], "Active");
    IS(table.cell[0][4], "8.1 MiB");
    IS(table.cell[0][5], "670.6 KiB");
    IS(table.cell[1][0], "lo");
    IS(table.cell[1][3], "Not active");
}

static void test_partitions(void) {
    struct procfacts_volume volume[2] = {{.device = "nvme0n1p2", .type = "xfs", .at = "/", .bytes = 68719476736ull},
                                         {.device = "nvme0n1p3", .type = "unknown", .bytes = 58777927680ull}};
    uint64_t free_bytes[2] = {17179869184ull, UINT64_MAX};
    pages_partitions(volume, free_bytes, 2, &table);
    CHECK(table.rows == 2);
    IS(table.cell[0][0], "nvme0n1p2");
    IS(table.cell[0][1], "/");
    IS(table.cell[0][3], "64.0");
    IS(table.cell[0][4], "16.0");
    IS(table.cell[0][5], "25%");
    IS(table.cell[1][3], "54.7");
    IS(table.cell[1][4], ""); /* not mounted: nothing known of its free space */
    IS(table.cell[1][5], "");
}

static void test_ports(void) {
    struct procfacts_socket tcp[1] = {{.local = "0.0.0.0:22", .remote = "0.0.0.0:0", .state = "LISTEN", .uid = 0}};
    struct procfacts_socket udp[1] = {{.local = "0.0.0.0:7", .remote = "0.0.0.0:0", .state = "", .uid = 5}};
    pages_ports(tcp, 1, udp, 1, &table);
    CHECK(table.rows == 2 && table.columns == 5);
    IS(table.cell[0][0], "tcp");
    IS(table.cell[0][3], "LISTEN");
    IS(table.cell[1][0], "udp");
    IS(table.cell[1][1], "0.0.0.0:7");
    IS(table.cell[1][4], "5");
}

static void test_temperatures(void) {
    struct procfacts_sensor sensor[2] = {{.name = "soc", .what = "SoC die", .now = 53595, .lowest = 47971, .highest = 54871},
                                         {.name = "nvme0", .what = "NVMe drive, composite", .now = 41850, .lowest = 39850, .highest = 44850}};
    pages_temperatures(sensor, 2, &table);
    CHECK(table.rows == 2 && table.columns == 5);
    IS(table.cell[0][0], "SoC die");
    IS(table.cell[0][1], "soc");
    IS(table.cell[0][2], "53.6 \u00b0C");
    IS(table.cell[0][3], "48.0 \u00b0C");
    IS(table.cell[1][4], "44.9 \u00b0C");
    CHECK(table.key[0] == 1 && table.key[1] == 2);
}

static void test_applications(void) {
    struct procfacts_window w[2] = {{.number = 7, .pid = 412, .title = "Terminal"}, {.number = 9, .title = "Files"}};
    pages_applications(w, 2, &table);
    CHECK(table.rows == 2 && table.columns == 3);
    IS(table.cell[0][0], "Terminal");
    IS(table.cell[0][1], "412");
    IS(table.cell[0][2], "Running");
    IS(table.cell[1][1], ""); /* an owner that is not known is not a number */
    CHECK(table.key[0] == 7 && table.key[1] == 9);
}

static void test_a_full_table_takes_no_more(void) {
    static struct procfacts_socket many[PAGES_ROWS + 10u];
    for (uint32_t i = 0; i < PAGES_ROWS + 10u; i++) {
        many[i].state = "";
    }
    pages_ports(many, PAGES_ROWS + 10u, many, 3, &table);
    CHECK(table.rows == PAGES_ROWS);
}

int main(void) {
    test_figures();
    test_names();
    test_history();
    test_processes();
    test_applications();
    test_temperatures();
    test_networking();
    test_partitions();
    test_ports();
    test_a_full_table_takes_no_more();
    printf("%s\n", failures == 0 ? "ok" : "FAILED");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
