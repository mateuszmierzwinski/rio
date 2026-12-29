/* sysarea: a copy of the system-information area is checked before it is believed, decoded, and
 * two pictures give rates. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/sysinfo.h"
#include "sysarea.h"

static int failures;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static uint8_t area[SYSINFO_BYTES];
static struct sysarea_picture before, now;

/* An area as the kernel writes it: two processors, two processes, one mount. */
static struct sysinfo_header *an_area(uint64_t at_ns, uint64_t busy0, uint64_t cpu_ns_of_second) {
    struct sysinfo_header *h = (struct sysinfo_header *)area;
    struct sysinfo_cpu cpu[2] = {{busy0, 0, 1000 - busy0}, {10, 10, 980}};
    struct sysinfo_proc proc[2] = {{.pid = 1, .state = 'R', .memory_bytes = 2048 * 1024, .name = "init"},
                                   {.pid = 7, .ppid = 1, .uid = 1000, .fds = 4, .nice = -5, .state = 'Z',
                                    .memory_bytes = 1024, .alive_s = 9, .cpu_ns = cpu_ns_of_second, .name = "worker"}};
    struct sysinfo_mount mount = {.source = "ROOT", .at = "/", .type = "xfs"};
    memset(area, 0, sizeof area);
    *h = (struct sysinfo_header){.magic = SYSINFO_MAGIC, .version = SYSINFO_VERSION, .changes = 2, .sampled_ns = at_ns,
                                 .total_kb = 8000, .free_kb = 5000, .available_kb = 6000, .cached_kb = 900,
                                 .load = {138, 132, 80}, .threads = 134, .temp_millidegrees = 53595, .temp_valid = 1,
                                 .ncpus = 2, .cpus_at = 256, .cpu_bytes = sizeof cpu[0],
                                 .nprocs = 2, .procs_at = 512, .proc_bytes = sizeof proc[0],
                                 .nmounts = 1, .mounts_at = 1024, .mount_bytes = sizeof mount};
    memcpy(h->kernel, "minikern version 1.1", 21);
    memcpy(area + 256, cpu, sizeof cpu);
    memcpy(area + 512, proc, sizeof proc);
    memcpy(area + 1024, &mount, sizeof mount);
    return h;
}

static void test_a_sound_area_is_decoded(void) {
    an_area(1000000000ull, 100, 0);
    CHECK(sysarea_decode(area, sizeof area, &now));
    CHECK(now.total_kb == 8000 && now.available_kb == 6000 && sysarea_used_kb(&now) == 2000);
    CHECK(now.load[0] == 138 && now.threads == 134 && now.temp_valid && now.temp_millidegrees == 53595);
    CHECK(now.ncpus == 2 && now.cpu[0].busy == 100 && now.cpu[0].total == 1000 && now.cpu[1].busy == 20);
    CHECK(now.nprocesses == 2 && now.process[0].pid == 1 && now.process[0].memory_kb == 2048);
    CHECK(now.process[1].state == 'Z' && now.process[1].nice == -5 && strcmp(now.process[1].name, "worker") == 0);
    CHECK(now.nmounts == 1 && strcmp(now.mount[0].at, "/") == 0 && strcmp(now.mount[0].type, "xfs") == 0);
    CHECK(strcmp(now.kernel, "minikern version 1.1") == 0);
    CHECK(now.cpu_percent == 0 && now.process[1].cpu_permille == 0);
}

static void test_what_cannot_be_believed_is_refused(void) {
    struct sysinfo_header *h;
    memset(&now, 0x55, sizeof now);
    h = an_area(1, 0, 0);
    h->magic ^= 1u;
    CHECK(!sysarea_decode(area, sizeof area, &now));
    h = an_area(1, 0, 0);
    h->version = SYSINFO_VERSION + 1u;
    CHECK(!sysarea_decode(area, sizeof area, &now));
    h = an_area(1, 0, 0);
    h->changes = 3; /* the kernel is writing */
    CHECK(!sysarea_decode(area, sizeof area, &now));
    h = an_area(1, 0, 0);
    h->nprocs = SYSAREA_PROCESSES + 1u;
    CHECK(!sysarea_decode(area, sizeof area, &now));
    h = an_area(1, 0, 0);
    h->procs_at = SYSINFO_BYTES - 8u; /* the table runs off the end */
    CHECK(!sysarea_decode(area, sizeof area, &now));
    h = an_area(1, 0, 0);
    h->proc_bytes = 8; /* records shorter than this reader's */
    CHECK(!sysarea_decode(area, sizeof area, &now));
    h = an_area(1, 0, 0);
    h->mounts_at = 0xfffffff0u;
    CHECK(!sysarea_decode(area, sizeof area, &now));
    CHECK(!sysarea_decode(area, 100, &now) && !sysarea_decode(NULL, sizeof area, &now));
    CHECK(((const uint8_t *)&now)[0] == 0x55); /* a refused copy writes nothing */
}

static void test_a_name_without_an_end_is_ended(void) {
    struct sysinfo_proc r;
    an_area(1, 0, 0);
    memcpy(&r, area + 512, sizeof r);
    memset(r.name, 'x', sizeof r.name);
    memcpy(area + 512, &r, sizeof r);
    CHECK(sysarea_decode(area, sizeof area, &now));
    CHECK(strlen(now.process[0].name) == sizeof now.process[0].name - 1u);
}

static void test_two_pictures_give_rates(void) {
    an_area(1000000000ull, 100, 0);
    CHECK(sysarea_decode(area, sizeof area, &before));
    {
        struct sysinfo_cpu cpu[2] = {{150, 0, 950}, {10, 10, 1080}}; /* a second later: 50 of 100 busy, 0 of 100 */
        an_area(2000000000ull, 100, 250000000ull);
        memcpy(area + 256, cpu, sizeof cpu);
    }
    CHECK(sysarea_decode(area, sizeof area, &now));
    sysarea_rates(&before, &now);
    CHECK(now.cpu[0].percent == 50 && now.cpu[1].percent == 0 && now.cpu_percent == 25);
    CHECK(now.process[1].cpu_permille == 250 && now.process[0].cpu_permille == 0);
}

static void test_no_rate_without_time_or_the_same_process(void) {
    an_area(2000000000ull, 100, 0);
    CHECK(sysarea_decode(area, sizeof area, &before));
    an_area(2000000000ull, 100, 900);
    CHECK(sysarea_decode(area, sizeof area, &now));
    sysarea_rates(&before, &now); /* no time passed */
    CHECK(now.process[1].cpu_permille == 0 && now.cpu_percent == 0);
    an_area(3000000000ull, 100, 900);
    CHECK(sysarea_decode(area, sizeof area, &now));
    memcpy(now.process[1].name, "another", 8); /* the pid was given to another program */
    sysarea_rates(&before, &now);
    CHECK(now.process[1].cpu_permille == 0);
    sysarea_rates(NULL, &now);
}

int main(void) {
    test_a_sound_area_is_decoded();
    test_what_cannot_be_believed_is_refused();
    test_a_name_without_an_end_is_ended();
    test_two_pictures_give_rates();
    test_no_rate_without_time_or_the_same_process();
    printf("%s\n", failures == 0 ? "ok" : "FAILED");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
