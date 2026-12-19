/* The firmware's log as text (drivers/pvr/pvr_fwtrace.h): a known entry as
 * Linux prints it, the ring's edge, rubbish, and every text of the table. */
#include "drivers/pvr/pvr_fwtrace.h"

#include <stdio.h>
#include <string.h>

#include "ktest.h"
#include "pvr_rogue_fwif_sf.h"

static uint32_t ring[PVR_FWTRACE_WORDS];
static struct pvr_fwtrace t;
static char line[PVR_FWTRACE_LINE];

static uint32_t id_of(const char *text) {
    for (uint32_t i = 0; i < sizeof stid_fmts / sizeof stid_fmts[0]; i++) {
        if (strcmp(stid_fmts[i].name, text) == 0) {
            return stid_fmts[i].id;
        }
    }
    return 0;
}

static uint32_t put(uint32_t at, uint32_t id, uint32_t time, const uint32_t *values) {
    const uint32_t head[] = {id, 0, time << ROGUE_FWT_TIMESTAMP_TIME_SHIFT};
    for (uint32_t i = 0; i < 3 + ROGUE_FW_SF_PARAMNUM(id); i++) {
        ring[at++ % PVR_FWTRACE_WORDS] = i < 3 ? head[i] : values[i - 3];
    }
    return at % PVR_FWTRACE_WORDS;
}

/* Two lines of refs/linux-oracle/fwtrace/t1_instance.txt, over the edge. */
static void test_as_linux_prints_it(void) {
    const uint32_t a[] = {6, 0x2abc0066, 0}, b[] = {6, 1};
    uint32_t end;
    memset(ring, 0, sizeof ring);
    end = put(PVR_FWTRACE_WORDS - 4, id_of("KCCB Slot %u: Cmd=0x%08x, OSid=%u"), 1354952, a);
    end = put(end, id_of("KCCB Slot %u: Return value %u"), 1354986, b);
    pvr_fwtrace_open(&t, ring, end);
    KTEST_CHECK(pvr_fwtrace_next(&t, line, sizeof line) == strlen(line));
    KTEST_CHECK(strcmp(line, "[1354952] : KCCB Slot 6: Cmd=0x2abc0066, OSid=0\n") == 0);
    (void)pvr_fwtrace_next(&t, line, sizeof line);
    KTEST_CHECK(strcmp(line, "[1354986] : KCCB Slot 6: Return value 1\n") == 0);
    KTEST_CHECK(pvr_fwtrace_next(&t, line, sizeof line) == 0);
}

static void test_rubbish(void) {
    uint32_t rng = 3, lines = 0;
    for (uint32_t i = 0; i < PVR_FWTRACE_WORDS; i++) {
        rng = rng * 1664525u + 1013904223u;
        ring[i] = rng % 3 == 0 ? ROGUE_FW_LOG_IDMARKER | (rng >> 12) : rng;
    }
    pvr_fwtrace_open(&t, ring, 0xffffffffu);
    while (pvr_fwtrace_next(&t, line, sizeof line) != 0) {
        KTEST_CHECK(strlen(line) < sizeof line);
        lines++;
    }
    KTEST_CHECK(lines <= PVR_FWTRACE_WORDS / 3);
}

/* Each text takes as many values as its id says, all of 32 bits and none an
 * address, and comes out as the C library prints it. */
static void test_every_text(void) {
    const uint32_t v[15] = {1, 0x80000002u, 3, 0xffffffffu, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    char want[512], head[32];
    uint32_t wrong = 0;
    for (uint32_t i = 1; i + 1 < sizeof stid_fmts / sizeof stid_fmts[0]; i++) {
        const char *f = stid_fmts[i].name;
        uint32_t conversions = 0;
        for (const char *p = f; (p = strchr(p, '%')) != NULL; p++) {
            p++;
            p += strspn(p, "0123456789.");
            conversions += *p != '%';
            wrong += strchr("duxX%", *p) == NULL;
        }
        wrong += conversions > ROGUE_FW_SF_PARAMNUM(stid_fmts[i].id);
        memset(ring, 0, sizeof ring);
        (void)put(0, stid_fmts[i].id, 42, v);
        pvr_fwtrace_open(&t, ring, 0);
        (void)pvr_fwtrace_next(&t, line, sizeof line);
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#pragma clang diagnostic ignored "-Wformat-security"
        snprintf(want, sizeof want, f, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11],
                 v[12], v[13], v[14]);
        snprintf(head, sizeof head, "[42] : ");
        if (conversions == ROGUE_FW_SF_PARAMNUM(stid_fmts[i].id) &&
            (strncmp(line, head, 7) != 0 || strncmp(line + 7, want, strlen(want)) != 0)) {
            printf("# %u: %s# %s\n", i, line, want);
            wrong++;
        }
        if (conversions != ROGUE_FW_SF_PARAMNUM(stid_fmts[i].id)) {
            printf("# %u has %u conversions for %u values: %s\n", i, conversions, ROGUE_FW_SF_PARAMNUM(stid_fmts[i].id), f);
        }
    }
    KTEST_CHECK(wrong == 0);
}

static void test_an_assertion(void) {
    static struct rogue_fwif_tracebuf_space s;
    KTEST_CHECK(!pvr_fwtrace_assert(&s, line, sizeof line));
    strcpy(s.assert_buf.info, "a == b");
    strcpy(s.assert_buf.path, "some/file\x01.c");
    s.assert_buf.line_num = 77;
    KTEST_CHECK(pvr_fwtrace_assert(&s, line, sizeof line));
    KTEST_CHECK(strcmp(line, "ASSERTION a == b failed at some/file?.c:77\n") == 0);
    memset(s.assert_buf.info, 'x', sizeof s.assert_buf.info); /* without an end */
    memset(s.assert_buf.path, 'y', sizeof s.assert_buf.path);
    KTEST_CHECK(pvr_fwtrace_assert(&s, line, sizeof line) && strlen(line) < sizeof line);
}

int main(void) {
    KTEST_RUN(test_as_linux_prints_it);
    KTEST_RUN(test_rubbish);
    KTEST_RUN(test_every_text);
    KTEST_RUN(test_an_assertion);
    return ktest_failures();
}
