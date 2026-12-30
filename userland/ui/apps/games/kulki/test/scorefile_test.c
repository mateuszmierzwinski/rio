/* scorefile: what a file's text says (hostile files included), a score's text, the path, and a file written and read back. */
#define _GNU_SOURCE
#include "scorefile.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"

static uint32_t said(const char *text) {
    return scorefile_parse(text, strlen(text));
}

static void test_a_score_is_read(void) {
    CHECK(said("0") == 0);
    CHECK(said("7") == 7);
    CHECK(said("1250\n") == 1250);
    CHECK(said("999999999\n") == SCOREFILE_MOST);
    CHECK(said("000000042") == 42);
}

static void test_hostile_text_is_no_score(void) {
    static const char *const hostile[] = {
        "",           "\n",          " 12",         "12 ",       "-5",        "+5",        "12a",
        "a12",        "0x10",        "1e9",         "12\n\n",    "12\n13\n",  "12\r\n",    "1.5",
        "1000000000", "4294967296",  "99999999999999999999999999999999999999",
        "\xff\xfe\xfd", "١٢٣",       "12\t",
    };
    for (size_t i = 0; i < sizeof hostile / sizeof hostile[0]; i++) {
        CHECK(said(hostile[i]) == 0);
    }
    CHECK(scorefile_parse("12\0" "34", 5) == 0);  /* a zero byte inside */
    CHECK(scorefile_parse("123456", 3) == 123);   /* only the bytes given are read */
    CHECK(scorefile_parse("123456", 0) == 0);
}

static void test_an_overlong_line_is_no_score(void) {
    char line[5000];
    memset(line, '7', sizeof line);
    CHECK(scorefile_parse(line, sizeof line) == 0);
    memset(line, 'x', sizeof line);
    CHECK(scorefile_parse(line, sizeof line) == 0);
}

static void test_a_score_as_text(void) {
    char text[SCOREFILE_TEXT];
    CHECK(scorefile_format(0, text) == 2 && strcmp(text, "0\n") == 0);
    CHECK(scorefile_format(1250, text) == 5 && strcmp(text, "1250\n") == 0);
    CHECK(scorefile_format(UINT32_MAX, text) == 10 && strcmp(text, "999999999\n") == 0); /* held at the most */
    CHECK(scorefile_parse(text, strlen(text)) == SCOREFILE_MOST);
}

static void test_the_path(void) {
    char path[SCOREFILE_PATH], small[24];
    CHECK(scorefile_path("/root", "kulki", path, sizeof path) && strcmp(path, "/root/.config/rio/games/kulki.score") == 0);
    CHECK(!scorefile_path(NULL, "kulki", path, sizeof path) && path[0] == '\0');
    CHECK(!scorefile_path("", "kulki", path, sizeof path));
    CHECK(!scorefile_path("relative", "kulki", path, sizeof path));
    CHECK(!scorefile_path("/root", NULL, path, sizeof path));
    CHECK(!scorefile_path("/root", "", path, sizeof path));
    CHECK(!scorefile_path("/root", "../../etc/passwd", path, sizeof path));
    CHECK(!scorefile_path("/root", "Kulki", path, sizeof path));
    CHECK(!scorefile_path("/root", "kulki", small, sizeof small) && small[0] == '\0'); /* would not fit */
    CHECK(!scorefile_path("/root", "kulki", small, 0));
}

/* A path for this test's files, under the place Bazel gives a test to write in. */
static void in_the_test_directory(char *path, size_t room, const char *name) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(path, room, "%s/scorefile-%d/%s", tmp != NULL ? tmp : "/tmp", (int)getpid(), name);
}

static void put(const char *path, const char *bytes, size_t length) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0 && write(fd, bytes, length) == (ssize_t)length);
    close(fd);
}

static void test_written_and_read_back(void) {
    char path[SCOREFILE_PATH], fresh[SCOREFILE_PATH + 8u];
    struct stat st;
    in_the_test_directory(path, sizeof path, "deep/er/kulki.score");
    snprintf(fresh, sizeof fresh, "%s.new", path);
    CHECK(scorefile_read(path) == 0);          /* not there yet */
    CHECK(scorefile_write(path, 1250));        /* its directories are made */
    CHECK(scorefile_read(path) == 1250);
    CHECK(scorefile_write(path, 99));          /* and written over */
    CHECK(scorefile_read(path) == 99);
    CHECK(stat(fresh, &st) != 0);              /* nothing is left beside it */
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
}

static void test_hostile_files_read_as_nought(void) {
    char path[SCOREFILE_PATH], big[4096];
    in_the_test_directory(path, sizeof path, "hostile.score");
    CHECK(scorefile_write(path, 5));
    put(path, "", 0);
    CHECK(scorefile_read(path) == 0);
    put(path, "garbage\n", 8);
    CHECK(scorefile_read(path) == 0);
    put(path, "99999999999999999999\n", 21);
    CHECK(scorefile_read(path) == 0);
    memset(big, '1', sizeof big);
    put(path, big, sizeof big);
    CHECK(scorefile_read(path) == 0);
    put(path, "321\n", 4);
    CHECK(scorefile_read(path) == 321);
}

static void test_what_cannot_be_written(void) {
    char path[SCOREFILE_PATH], under[SCOREFILE_PATH + 32u], longest[SCOREFILE_PATH + 64u];
    in_the_test_directory(path, sizeof path, "plain.score");
    CHECK(scorefile_write(path, 8));
    snprintf(under, sizeof under, "%s/under.score", path); /* a file where a directory is needed */
    CHECK(!scorefile_write(under, 9));
    CHECK(scorefile_read(path) == 8);                      /* and the file there is as it was */
    memset(longest, 'a', sizeof longest - 1u);
    longest[0] = '/', longest[sizeof longest - 1u] = '\0';
    CHECK(!scorefile_write(longest, 9));
    CHECK(scorefile_read("/") == 0);                       /* a directory is no score file */
}

int main(void) {
    test_a_score_is_read();
    test_hostile_text_is_no_score();
    test_an_overlong_line_is_no_score();
    test_a_score_as_text();
    test_the_path();
    test_written_and_read_back();
    test_hostile_files_read_as_nought();
    test_what_cannot_be_written();
    return failures;
}
