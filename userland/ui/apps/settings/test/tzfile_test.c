/* The time zone file made here (tzfile.h), checked against known moments
 * and read back by this machine's own C library. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "tzfile.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static const struct tz_zone *zone(const char *posix_start) {
    uint32_t count = 0;
    const struct tz_zone *z = tzfile_zones(&count);
    for (uint32_t i = 0; i < count; i++) {
        if (strncmp(z[i].posix, posix_start, strlen(posix_start)) == 0) {
            return &z[i];
        }
    }
    return NULL;
}

/* Moments anybody can look up: the US changed on 2026-03-08 07:00 UTC and
 * 2026-11-01 06:00 UTC; central Europe on 2026-03-29 and 2026-10-25, both
 * at 01:00 UTC. */
static void test_known_changes(void) {
    const struct tz_zone *ny = zone("EST5EDT"), *waw = zone("CET-1CEST"), *syd = zone("AEST-10AEDT");
    CHECK(tzfile_change_at(2026, ny->to_dst, ny->std_off) == 1772953200);
    CHECK(tzfile_change_at(2026, ny->to_std, ny->dst_off) == 1793512800);
    CHECK(tzfile_change_at(2026, waw->to_dst, waw->std_off) == 1774746000);
    CHECK(tzfile_change_at(2026, waw->to_std, waw->dst_off) == 1792890000);
    CHECK(tzfile_change_at(2026, syd->to_std, syd->dst_off) == 1775318400); /* 2026-04-05 03:00 AEDT = 04-04 16:00 UTC */
    CHECK(tzfile_change_at(2024, waw->to_dst, waw->std_off) == 1711846800); /* the last Sunday was the 31st: week 5 */
}

/* The hour a made file gives at `when`, by this machine's C library. */
static int hour_by(const struct tz_zone *z, time_t when, int *is_dst) {
    uint8_t file[TZFILE_BYTES];
    char path[64] = "/tmp/tzfile_test_XXXXXX", env[80];
    size_t n = tzfile_make(z, file);
    int fd = mkstemp(path);
    struct tm tm;
    CHECK(fd >= 0 && n < TZFILE_BYTES && write(fd, file, n) == (ssize_t)n);
    close(fd);
    snprintf(env, sizeof env, ":%s", path);
    setenv("TZ", env, 1);
    tzset();
    localtime_r(&when, &tm);
    unlink(path);
    *is_dst = tm.tm_isdst;
    return tm.tm_hour;
}

static void test_files_read_back(void) {
    int dst = 0;
    time_t winter = 1798113600 /* 2026-12-24 12:00 UTC */, summer = 1782302400 /* 2026-06-24 12:00 UTC */;
    time_t far = 2540376000 /* 2050-07-02 12:00 UTC: past the file's years, by its rule */;
    CHECK(hour_by(zone("EST5EDT"), winter, &dst) == 7 && dst == 0);
    CHECK(hour_by(zone("EST5EDT"), summer, &dst) == 8 && dst == 1);
    CHECK(hour_by(zone("EST5EDT"), far, &dst) == 8 && dst == 1);
    CHECK(hour_by(zone("CET-1CEST"), winter, &dst) == 13 && dst == 0);
    CHECK(hour_by(zone("CET-1CEST"), summer, &dst) == 14 && dst == 1);
    CHECK(hour_by(zone("AEST-10AEDT"), winter, &dst) == 23 && dst == 1); /* summer there */
    CHECK(hour_by(zone("AEST-10AEDT"), summer, &dst) == 22 && dst == 0);
    CHECK(hour_by(zone("JST-9"), winter, &dst) == 21 && dst == 0);
    CHECK(hour_by(zone("UTC0"), winter, &dst) == 12 && dst == 0);
    CHECK(hour_by(zone("EST5EDT"), 1772953199, &dst) == 1 && dst == 0); /* the second before the change: 01:59:59 EST */
    CHECK(hour_by(zone("EST5EDT"), 1772953200, &dst) == 3 && dst == 1); /* and at it: 03:00 EDT */
}

static void test_which_zone_a_file_is(void) {
    uint32_t count = 0;
    const struct tz_zone *z = tzfile_zones(&count);
    uint8_t file[TZFILE_BYTES];
    CHECK(count >= 2 && count <= 12 && strcmp(z[0].posix, "UTC0") == 0);
    for (uint32_t i = 0; i < count; i++) {
        size_t n = tzfile_make(&z[i], file);
        CHECK(n > 40 && n < TZFILE_BYTES && tzfile_which(file, n) == i && strlen(z[i].title) < 40);
        CHECK(tzfile_which(file, n - 1) == 0 && tzfile_which(file, 3) == 0); /* cut short: UTC */
    }
    CHECK(tzfile_which((const uint8_t *)"", 0) == 0 && tzfile_which((const uint8_t *)"TZif2\nXYZ9\n", 11) == 0);
    CHECK(tzfile_which((const uint8_t *)"nonsense that is no zone file\n", 30) == 0);
}

int main(void) {
    test_known_changes();
    test_files_read_back();
    test_which_zone_a_file_is();
    return failures != 0;
}
