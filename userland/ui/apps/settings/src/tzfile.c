#include "tzfile.h"

#include <stdbool.h>
#include <string.h>

#define US {3, 2, 0, 2}, {11, 1, 0, 2}
#define NONE {0, 0, 0, 0}, {0, 0, 0, 0}

static const struct tz_zone zones[] = {
    {"UTC", "UTC0", 0, 0, "UTC", "UTC", NONE},
    {"Pacific Time (Los Angeles)", "PST8PDT,M3.2.0,M11.1.0", -8 * 3600, -7 * 3600, "PST", "PDT", US},
    {"Mountain Time (Denver)", "MST7MDT,M3.2.0,M11.1.0", -7 * 3600, -6 * 3600, "MST", "MDT", US},
    {"Central Time (Chicago)", "CST6CDT,M3.2.0,M11.1.0", -6 * 3600, -5 * 3600, "CST", "CDT", US},
    {"Eastern Time (New York)", "EST5EDT,M3.2.0,M11.1.0", -5 * 3600, -4 * 3600, "EST", "EDT", US},
    {"London, Dublin, Lisbon", "GMT0BST,M3.5.0/1,M10.5.0", 0, 3600, "GMT", "BST", {3, 5, 0, 1}, {10, 5, 0, 2}},
    {"Warsaw, Berlin, Paris", "CET-1CEST,M3.5.0,M10.5.0/3", 3600, 7200, "CET", "CEST", {3, 5, 0, 2}, {10, 5, 0, 3}},
    {"Kyiv, Helsinki, Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4", 7200, 10800, "EET", "EEST", {3, 5, 0, 3}, {10, 5, 0, 4}},
    {"India", "IST-5:30", 19800, 19800, "IST", "IST", NONE},
    {"China, Singapore", "CST-8", 8 * 3600, 8 * 3600, "CST", "CST", NONE},
    {"Japan, Korea", "JST-9", 9 * 3600, 9 * 3600, "JST", "JST", NONE},
    {"Sydney, Melbourne", "AEST-10AEDT,M10.1.0,M4.1.0/3", 10 * 3600, 11 * 3600, "AEST", "AEDT", {10, 1, 0, 2}, {4, 1, 0, 3}},
};

const struct tz_zone *tzfile_zones(uint32_t *count) {
    *count = sizeof zones / sizeof zones[0];
    return zones;
}

/* Days from 1970-01-01 to a date of the Gregorian calendar. */
static int64_t days_to(int32_t y, int32_t m, int32_t d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static int32_t days_in(int32_t year, int32_t month) {
    return (int32_t)(days_to(month == 12 ? year + 1 : year, month == 12 ? 1 : month + 1, 1) - days_to(year, month, 1));
}

int64_t tzfile_change_at(int32_t year, struct tz_change c, int32_t off) {
    int64_t first = days_to(year, c.month, 1);
    int32_t weekday_of_first = (int32_t)(((first + 4) % 7 + 7) % 7); /* 1970-01-01 was a Thursday */
    int32_t day = 1 + (c.weekday - weekday_of_first + 7) % 7 + 7 * (c.week - 1);
    while (day > days_in(year, c.month)) {
        day -= 7; /* week 5 means the last */
    }
    return (first + day - 1) * 86400 + (int64_t)c.hour * 3600 - off;
}

static size_t put32(uint8_t *out, size_t at, uint32_t v) {
    out[at] = (uint8_t)(v >> 24), out[at + 1] = (uint8_t)(v >> 16), out[at + 2] = (uint8_t)(v >> 8), out[at + 3] = (uint8_t)v;
    return at + 4;
}

static size_t put64(uint8_t *out, size_t at, int64_t v) {
    return put32(out, put32(out, at, (uint32_t)((uint64_t)v >> 32)), (uint32_t)(uint64_t)v);
}

/* A TZif header: the version, then how many of each thing follow. */
static size_t header(uint8_t *out, size_t at, uint32_t changes, uint32_t types, uint32_t names) {
    memcpy(out + at, "TZif2", 5);
    memset(out + at + 5, 0, 15);
    at = put32(out, put32(out, put32(out, at + 20, 0), 0), 0);
    return put32(out, put32(out, put32(out, at, changes), types), names);
}

/* The zone's two kinds of time (standard first, so that it is what holds
 * before the first change), and their names. */
static size_t types_and_names(const struct tz_zone *z, uint8_t *out, size_t at) {
    size_t std_len = strlen(z->std_name) + 1u, dst_len = strlen(z->dst_name) + 1u;
    at = put32(out, at, (uint32_t)z->std_off);
    out[at++] = 0, out[at++] = 0;
    at = put32(out, at, (uint32_t)z->dst_off);
    out[at++] = 1, out[at++] = (uint8_t)std_len;
    memcpy(out + at, z->std_name, std_len);
    memcpy(out + at + std_len, z->dst_name, dst_len);
    return at + std_len + dst_len;
}

/* The changes of the years the file covers, in order, each with the kind of
 * time it begins (*kinds: 1 summer, 0 standard). How many. */
static uint32_t changes_of(const struct tz_zone *z, int64_t *when, uint8_t *kinds) {
    uint32_t n = 0;
    for (int32_t year = TZFILE_FROM; z->std_off != z->dst_off && year <= TZFILE_TO; year++) {
        int64_t to_dst = tzfile_change_at(year, z->to_dst, z->std_off), to_std = tzfile_change_at(year, z->to_std, z->dst_off);
        bool north = to_dst < to_std; /* south of the equator summer time ends first in the year */
        when[n] = north ? to_dst : to_std, kinds[n++] = north ? 1 : 0;
        when[n] = north ? to_std : to_dst, kinds[n++] = north ? 0 : 1;
    }
    return n;
}

size_t tzfile_make(const struct tz_zone *z, uint8_t *out) {
    int64_t when[2 * (TZFILE_TO - TZFILE_FROM + 1)];
    uint8_t kinds[2 * (TZFILE_TO - TZFILE_FROM + 1)];
    uint32_t n = changes_of(z, when, kinds), names = (uint32_t)(strlen(z->std_name) + strlen(z->dst_name) + 2u);
    size_t at = header(out, 0, 0, 2, names); /* the old, 32-bit part: no changes, the same two kinds */
    at = types_and_names(z, out, at);
    at = header(out, at, n, 2, names);
    for (uint32_t i = 0; i < n; i++) {
        at = put64(out, at, when[i]);
    }
    memcpy(out + at, kinds, n);
    at = types_and_names(z, out, at + n);
    out[at++] = '\n';
    memcpy(out + at, z->posix, strlen(z->posix));
    at += strlen(z->posix);
    out[at++] = '\n';
    return at;
}

uint32_t tzfile_which(const uint8_t *file, size_t n) {
    size_t from = n >= 2 ? n - 2 : 0;
    if (n < 8 || memcmp(file, "TZif", 4) != 0 || file[n - 1] != '\n') {
        return 0;
    }
    while (from > 0 && file[from] != '\n') {
        from--;
    }
    for (uint32_t i = 0; i < sizeof zones / sizeof zones[0]; i++) {
        size_t len = strlen(zones[i].posix);
        if (file[from] == '\n' && n - from - 2 == len && memcmp(file + from + 1, zones[i].posix, len) == 0) {
            return i;
        }
    }
    return 0;
}
