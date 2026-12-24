/* What System Settings shows (facts.h): the parsers, with hostile text. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "facts.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static void test_a_value_by_its_key(void) {
    const char *display = "state: up\nmode: 1280x720\nrefresh_mhz: 60000\nmonitor: present\nmodes: none";
    char v[16] = "untouched";
    CHECK(facts_value(display, "mode", v, sizeof v) && strcmp(v, "1280x720") == 0);
    CHECK(facts_value(display, "state", v, sizeof v) && strcmp(v, "up") == 0);
    CHECK(facts_value(display, "modes", v, sizeof v) && strcmp(v, "none") == 0); /* the last line, no newline */
    strcpy(v, "untouched");
    CHECK(!facts_value(display, "mod", v, sizeof v) && strcmp(v, "untouched") == 0); /* a key's beginning is not the key */
    CHECK(!facts_value(display, "onitor", v, sizeof v) && !facts_value("", "mode", v, sizeof v));
    CHECK(facts_value("k: a value far longer than the room it is given\n", "k", v, sizeof v) && strlen(v) == sizeof v - 1u);
    CHECK(facts_value("k:\n", "k", v, sizeof v) && v[0] == '\0');
}

static void test_sizes_and_shares(void) {
    char s[24];
    facts_size(0, s, sizeof s);
    CHECK(strcmp(s, "0 B") == 0);
    facts_size(12u * 1024u, s, sizeof s);
    CHECK(strcmp(s, "12 KiB") == 0);
    facts_size(536870912ull, s, sizeof s);
    CHECK(strcmp(s, "512 MiB") == 0);
    facts_size(68719476736ull, s, sizeof s);
    CHECK(strcmp(s, "64.0 GiB") == 0);
    facts_size(1610612736ull, s, sizeof s);
    CHECK(strcmp(s, "1.5 GiB") == 0);
    facts_size(UINT64_MAX, s, sizeof s);
    CHECK(strstr(s, "TiB") != NULL);
    CHECK(facts_share(0, 0) == 0 && facts_share(5, 0) == 0 && facts_share(50, 100) == 50);
    CHECK(facts_share(100, 100) == 100 && facts_share(500, 100) == 100 && facts_share(1, 3) >= 0 && facts_share(1, 3) <= 100);
    CHECK(facts_share(UINT64_MAX / 2u, UINT64_MAX) >= 49 && facts_share(UINT64_MAX / 2u, UINT64_MAX) <= 51);
}

static void test_refresh_processors_and_build(void) {
    char s[32];
    facts_refresh("60000", s, sizeof s);
    CHECK(strcmp(s, "60.000 Hz") == 0);
    facts_refresh("59999\n", s, sizeof s);
    CHECK(strcmp(s, "59.999 Hz") == 0);
    facts_refresh("fast", s, sizeof s);
    CHECK(strcmp(s, "unknown") == 0);
    facts_refresh("0", s, sizeof s);
    CHECK(strcmp(s, "unknown") == 0);
    facts_refresh("99999999999999999999", s, sizeof s);
    CHECK(strcmp(s, "unknown") == 0);
    CHECK(facts_processors("processor\t: 0\nhart\t: 1\n\nprocessor\t: 1\nisa: x\nprocessor\t: 2\n") == 3);
    CHECK(facts_processors("") == 0 && facts_processors("a processor\n") == 0);
    facts_build_time(0, s, sizeof s);
    CHECK(strcmp(s, "not stamped") == 0);
    facts_build_time(1798072494ull, s, sizeof s);
    CHECK(strncmp(s, "2026-12-2", 9) == 0 && strstr(s, "UTC") != NULL);
}

static void test_where_the_memory_is(void) {
    const char *meminfo = "MemTotal:  8000 kB\nMemFree:  5000 kB\nMemAvailable:  5300 kB\nBuffers: 0 kB\nCached:  400 kB\n"
                          "Dirty:  16 kB\nSwapTotal: 100 kB\nSwapFree: 60 kB\nAreas:  200 kB\nContigTotal: 300 kB\nContigFree: 84 kB\n";
    struct memory_facts m;
    facts_memory(meminfo, &m);
    CHECK(m.total == 8000u * 1024u && m.free == 5000u * 1024u && m.cached == 400u * 1024u && m.dirty == 16u * 1024u);
    CHECK(m.devices == 284u * 1024u && m.used == 2300u * 1024u); /* what is left is in use */
    CHECK(m.used + m.cached + m.dirty + m.devices + m.free == m.total);
    CHECK(m.available == 5300u * 1024u && m.swap_total == 100u * 1024u && m.swap_free == 60u * 1024u);
    facts_memory("MemTotal: 100 kB\nMemFree: 90 kB\nCached: 500 kB\nMemAvailable: 999 kB\n", &m); /* parts that claim more than there is */
    CHECK(m.free == 90u * 1024u && m.cached == 10u * 1024u && m.used == 0 && m.available == m.total);
    CHECK(m.used + m.cached + m.dirty + m.devices + m.free == m.total);
    facts_memory("", &m); /* another kernel's empty answer */
    CHECK(m.total == 0 && m.used == 0 && m.free == 0 && m.cached == 0);
    facts_memory("MemTotal: junk\nMemFree\nCached: -5 kB\n", &m);
    CHECK(m.total == 0 && m.used + m.cached + m.free == 0);
}

int main(void) {
    test_where_the_memory_is();
    test_a_value_by_its_key();
    test_sizes_and_shares();
    test_refresh_processors_and_build();
    srand(11);
    for (int round = 0; round < 20000; round++) { /* junk in: no crash, a terminated answer */
        char junk[200], v[12] = "";
        size_t n = (size_t)(rand() % (int)(sizeof junk - 1u));
        for (size_t i = 0; i < n; i++) junk[i] = (char)("mode: 0123\nstate\xff\t"[rand() % 18]);
        junk[n] = '\0';
        (void)facts_value(junk, "mode", v, sizeof v);
        CHECK(strlen(v) < sizeof v);
        (void)facts_processors(junk);
        facts_refresh(junk, v, sizeof v);
        CHECK(strlen(v) < sizeof v);
    }
    return failures != 0;
}
