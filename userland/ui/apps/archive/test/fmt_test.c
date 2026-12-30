#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "check.h"
#include "fmt.h"

static const char *size_of(uint64_t bytes) {
    static char out[FMT_SIZE];
    fmt_size(bytes, out, sizeof out);
    return out;
}

static void test_sizes(void) {
    CHECK(strcmp(size_of(0), "0 B") == 0);
    CHECK(strcmp(size_of(1023), "1023 B") == 0);
    CHECK(strcmp(size_of(1024), "1.0 KiB") == 0);
    CHECK(strcmp(size_of(1536), "1.5 KiB") == 0);
    CHECK(strcmp(size_of(5ull << 20), "5.0 MiB") == 0);
    CHECK(strcmp(size_of((1ull << 30) + (1ull << 29)), "1.5 GiB") == 0);
    CHECK(strcmp(size_of(UINT64_MAX), "15.9 EiB") == 0);
}

static void test_sizes_in_little_room(void) {
    char out[4];
    fmt_size(123456789, out, sizeof out);
    CHECK(strlen(out) == 3);
}

static void test_dates(void) {
    char out[FMT_DATE];
    setenv("TZ", "UTC", 1);
    tzset();
    fmt_date(1798642324, out, sizeof out);
    CHECK(strcmp(out, "2026-12-30 14:52") == 0);
    fmt_date(1, out, sizeof out);
    CHECK(strcmp(out, "1970-01-01 00:00") == 0);
}

static void test_dates_that_are_none(void) {
    char out[FMT_DATE] = "junk", small[4] = "zz";
    fmt_date(0, out, sizeof out);
    CHECK(out[0] == '\0');
    fmt_date(-5, out, sizeof out);
    CHECK(out[0] == '\0');
    fmt_date(INT64_MAX, out, sizeof out);
    CHECK(out[0] == '\0');
    fmt_date(1798642324, small, sizeof small);
    CHECK(small[0] == '\0');
    fmt_date(1798642324, small, 0);
}

static void test_types(void) {
    CHECK(strcmp(fmt_type(0), "File") == 0 && strcmp(fmt_type(1), "Folder") == 0 && strcmp(fmt_type(2), "Link") == 0);
    CHECK(strcmp(fmt_type(3), "Special") == 0 && strcmp(fmt_type(200), "Special") == 0);
}

static void test_cutting(void) {
    char text[32] = "a long name.txt", polish[32] = "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87", fits[32] = "short";
    fmt_cut(text, 6);
    CHECK(strcmp(text, "a long\xe2\x80\xa6") == 0);
    fmt_cut(polish, 3); /* in the middle of a character: cut before it */
    CHECK(strcmp(polish, "za\xe2\x80\xa6") == 0);
    fmt_cut(fits, 5);
    CHECK(strcmp(fits, "short") == 0);
    fmt_cut(fits, 0);
    CHECK(strcmp(fits, "\xe2\x80\xa6") == 0);
}

int main(void) {
    RUN(test_sizes);
    RUN(test_sizes_in_little_room);
    RUN(test_dates);
    RUN(test_dates_that_are_none);
    RUN(test_types);
    RUN(test_cutting);
    return check_failures != 0;
}
