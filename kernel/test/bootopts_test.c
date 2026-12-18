/* `/boot/cmdline.txt` merged into the command line: the shape accepted, and
 * every shape refused whole (bootopts.h). */
#include "core/bootopts.h"

#include <stdint.h>
#include <string.h>

#include "core/cmdline.h"
#include "core/errno.h"
#include "ktest.h"

static const char *const board = "console=sbi minikern.disk=nvme minikern.init=1";

/* What the notes said, counted per kind. */
struct notes {
    uint32_t n[4];
    char last[80];
};

static void record(void *self, enum bootopts_note what, const char *word, size_t len) {
    struct notes *s = self;
    size_t n = len < sizeof s->last - 1u ? len : sizeof s->last - 1u;
    s->n[what]++;
    memcpy(s->last, word, n);
    s->last[n] = '\0';
}

static int merge(const char *file, size_t len, char *out, size_t room, struct notes *s) {
    memset(s, 0, sizeof *s);
    return bootopts_merge(board, (const uint8_t *)file, len, out, room, record, s);
}

static int merge_text(const char *file, char *out, size_t room, struct notes *s) {
    return merge(file, strlen(file), out, room, s);
}

static void test_one_option_is_appended(void) {
    char out[256];
    struct notes s;
    KTEST_CHECK(merge_text("minikern.xfs_repair=check\n", out, sizeof out, &s) == KERR_OK);
    KTEST_CHECK_STR(out, "console=sbi minikern.disk=nvme minikern.init=1 minikern.xfs_repair=check");
    KTEST_CHECK(s.n[BOOTOPTS_TAKEN] == 1u);
    KTEST_CHECK(cmdline_equals(out, "minikern.xfs_repair", "check"));
}

static void test_no_newline_crlf_and_blanks(void) {
    char out[256];
    struct notes s;
    KTEST_CHECK(merge_text("minikern.xfs_repair=1", out, sizeof out, &s) == KERR_OK);
    KTEST_CHECK(cmdline_equals(out, "minikern.xfs_repair", "1"));
    KTEST_CHECK(merge_text("  minikern.a=1\tminikern.b \r\n\r\n  \n", out, sizeof out, &s) ==
                KERR_OK);
    KTEST_CHECK_STR(out, "console=sbi minikern.disk=nvme minikern.init=1 minikern.a=1 minikern.b");
    KTEST_CHECK(s.n[BOOTOPTS_TAKEN] == 2u);
}

static void test_empty_file_takes_nothing(void) {
    char out[256];
    struct notes s;
    KTEST_CHECK(merge("", 0, out, sizeof out, &s) == KERR_OK);
    KTEST_CHECK_STR(out, board);
    KTEST_CHECK(merge_text("\n", out, sizeof out, &s) == KERR_OK);
    KTEST_CHECK_STR(out, board);
}

/* `console=` or `root=` is not this file's business. */
static void test_other_options_are_ignored(void) {
    char out[256];
    struct notes s;
    KTEST_CHECK(merge_text("console=ttyS0 minikern.nodisklog root=/dev/x minikern", out,
                           sizeof out, &s) == KERR_OK);
    KTEST_CHECK_STR(out, "console=sbi minikern.disk=nvme minikern.init=1 minikern.nodisklog");
    KTEST_CHECK(s.n[BOOTOPTS_NOT_OURS] == 3u && s.n[BOOTOPTS_TAKEN] == 1u);
    KTEST_CHECK(!cmdline_equals(out, "console", "ttyS0"));
}

/* The firmware's options win, and the first of two copies in the file. */
static void test_duplicates_are_ignored(void) {
    char out[256];
    struct notes s;
    KTEST_CHECK(merge_text("minikern.disk=sd minikern.x=1 minikern.x=2 minikern.init=2", out,
                           sizeof out, &s) == KERR_OK);
    KTEST_CHECK(s.n[BOOTOPTS_ALREADY] == 3u && s.n[BOOTOPTS_TAKEN] == 1u);
    KTEST_CHECK(cmdline_equals(out, "minikern.disk", "nvme"));
    KTEST_CHECK(cmdline_equals(out, "minikern.x", "1"));
    KTEST_CHECK(cmdline_equals(out, "minikern.init", "1"));
}

static void test_malformed_keys(void) {
    char out[256];
    char long_key[100];
    struct notes s;
    KTEST_CHECK(merge_text("minikern.=1 minikern.ok", out, sizeof out, &s) == KERR_OK);
    KTEST_CHECK(s.n[BOOTOPTS_MALFORMED] == 1u && s.n[BOOTOPTS_TAKEN] == 1u);
    memset(long_key, 'k', sizeof long_key);
    memcpy(long_key, "minikern.", 9);
    KTEST_CHECK(merge(long_key, sizeof long_key, out, sizeof out, &s) == KERR_OK);
    KTEST_CHECK(s.n[BOOTOPTS_MALFORMED] == 1u);
    KTEST_CHECK_STR(out, board);
}

/* Refused whole: nothing of the file is taken, the line is the firmware's. */
static void test_hostile_files_are_refused_whole(void) {
    static char big[BOOTOPTS_FILE_MAX + 1u];
    char out[2048];
    struct notes s;
    static const char nul[] = "minikern.a=1\0minikern.b=1";
    memset(big, 'a', sizeof big);
    memcpy(big, "minikern.big=", 13);
    KTEST_CHECK(merge(big, sizeof big, out, sizeof out, &s) == KERR_FBIG);
    KTEST_CHECK_STR(out, board);
    KTEST_CHECK(merge(nul, sizeof nul - 1u, out, sizeof out, &s) == KERR_INVAL);
    KTEST_CHECK_STR(out, board);
    KTEST_CHECK(s.n[BOOTOPTS_TAKEN] == 0u);
    KTEST_CHECK(merge_text("minikern.a=1\nminikern.b=1\n", out, sizeof out, &s) == KERR_INVAL);
    KTEST_CHECK(merge_text("minikern.a=\x1b[2J", out, sizeof out, &s) == KERR_INVAL);
    KTEST_CHECK(merge_text("minikern.a=\xc3\xa9", out, sizeof out, &s) == KERR_INVAL);
    KTEST_CHECK(merge_text("minikern.a=1\rminikern.b", out, sizeof out, &s) == KERR_INVAL);
    KTEST_CHECK_STR(out, board);
}

/* The largest file accepted, merged whole into a buffer that just holds it. */
static void test_largest_file_and_room(void) {
    static char file[BOOTOPTS_FILE_MAX];
    char out[1024];
    struct notes s;
    size_t need = strlen(board) + 1u + sizeof file + 1u;
    memset(file, 'v', sizeof file);
    memcpy(file, "minikern.v=", 11);
    KTEST_CHECK(merge(file, sizeof file, out, need, &s) == KERR_OK);
    KTEST_CHECK(strlen(out) == need - 1u && s.n[BOOTOPTS_TAKEN] == 1u);
    KTEST_CHECK(merge(file, sizeof file, out, need - 1u, &s) == KERR_NOSPC);
    KTEST_CHECK_STR(out, board);
    KTEST_CHECK(merge(file, sizeof file, out, 4u, &s) == KERR_NOSPC && out[0] == '\0');
}

static void test_bad_arguments(void) {
    char out[64];
    KTEST_CHECK(bootopts_merge(NULL, (const uint8_t *)"", 0, out, sizeof out, NULL, NULL) ==
                KERR_INVAL);
    KTEST_CHECK(bootopts_merge("", NULL, 3, out, sizeof out, NULL, NULL) == KERR_INVAL);
    KTEST_CHECK(bootopts_merge("", (const uint8_t *)"minikern.a", 10, out, sizeof out, NULL,
                               NULL) == KERR_OK);
    KTEST_CHECK_STR(out, "minikern.a");
}

int main(void) {
    KTEST_RUN(test_one_option_is_appended);
    KTEST_RUN(test_no_newline_crlf_and_blanks);
    KTEST_RUN(test_empty_file_takes_nothing);
    KTEST_RUN(test_other_options_are_ignored);
    KTEST_RUN(test_duplicates_are_ignored);
    KTEST_RUN(test_malformed_keys);
    KTEST_RUN(test_hostile_files_are_refused_whole);
    KTEST_RUN(test_largest_file_and_room);
    KTEST_RUN(test_bad_arguments);
    return ktest_failures();
}
