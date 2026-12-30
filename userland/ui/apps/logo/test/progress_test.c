/* progress: the stars written and read back, and a file that is not what it should be read warily. */
#include "progress.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"

static struct progress p;
static char folder[PROGRESS_PATH - 64u];

static void parse(const char *text) {
    progress_parse(&p, text, strlen(text));
}

static void test_earning(void) {
    memset(&p, 0, sizeof p);
    CHECK(progress_earn(&p, 3, 2) && p.stars[3] == 2 && !progress_earn(&p, 3, 1) && p.stars[3] == 2); /* never fewer */
    CHECK(progress_earn(&p, 3, 99) && p.stars[3] == 3 && !progress_earn(&p, 3, 3));
    CHECK(!progress_earn(&p, LESSONS_MAX, 3) && !progress_earn(&p, 5, 0) && progress_total(&p) == 3);
}

static void test_written_and_read_back(void) {
    char text[PROGRESS_BYTES];
    struct progress back;
    memset(&p, 0, sizeof p);
    (void)progress_earn(&p, 0, 3), (void)progress_earn(&p, 7, 1), (void)progress_earn(&p, LESSONS_MAX - 1u, 2);
    CHECK(progress_format(&p, text, sizeof text) == strlen(text));
    CHECK(strcmp(text, "rio-logo stars 1\n0 3\n7 1\n23 2\n") == 0);
    progress_parse(&back, text, strlen(text));
    CHECK(memcmp(&back, &p, sizeof p) == 0);
    CHECK(progress_format(&p, text, 10) == 0 && progress_format(&p, text, 20) == 0); /* no room: nothing, not a half */
    memset(p.stars, 3, sizeof p.stars);
    CHECK(progress_format(&p, text, sizeof text) > 0 && progress_total(&p) == 3u * LESSONS_MAX); /* the fullest file fits */
}

static void test_what_is_not_the_format_is_passed_over(void) {
    parse("rio-logo stars 1\n0 3\nbanana\n1 2 3\n2  3\n 3 3\n4 3 \n5 3\n");
    CHECK(p.stars[0] == 3 && p.stars[5] == 3 && progress_total(&p) == 6);
    parse("rio-logo stars 1\n24 3\n999 3\n1 4\n1 99\n-1 3\n2 -1\n0x1 3\n");
    CHECK(progress_total(&p) == 0); /* numbers out of their bounds */
    parse("rio-logo stars 2\n0 3\n");
    CHECK(progress_total(&p) == 0); /* another format: not guessed at */
    parse("0 3\n");
    CHECK(progress_total(&p) == 0);
    parse("");
    CHECK(progress_total(&p) == 0);
    parse("rio-logo stars 1\n0 3");
    CHECK(progress_total(&p) == 0); /* a last line with no end may be half a line */
    parse("rio-logo stars 1\n00000000000000000000001 3\n4294967297 3\n1111 1\n");
    CHECK(progress_total(&p) == 0);
}

static void test_no_more_is_read_than_the_bound(void) {
    static char big[PROGRESS_BYTES * 4u];
    size_t n = (size_t)snprintf(big, sizeof big, "rio-logo stars 1\n");
    memset(big + n, '\n', sizeof big - n - 8u);
    memcpy(big + sizeof big - 8u, "\n9 3\n", 5);
    progress_parse(&p, big, sizeof big - 3u);
    CHECK(progress_total(&p) == 0); /* the line past the bound was not looked at */
    progress_parse(&p, "rio-logo stars 1\n1 1\n\0 2 2\n", 27);
    CHECK(p.stars[1] == 1 && progress_total(&p) == 1);
}

static void test_paths(void) {
    char path[PROGRESS_PATH];
    CHECK(progress_path("/root", path, sizeof path) && strcmp(path, "/root/.config/rio/logo/progress") == 0);
    CHECK(!progress_path(NULL, path, sizeof path) && !progress_path("", path, sizeof path) && !progress_path("relative", path, sizeof path));
    CHECK(!progress_path("/root", path, 10));
}

static void test_the_file(void) {
    char path[PROGRESS_PATH], other[PROGRESS_PATH];
    struct progress back;
    struct stat st;
    CHECK(progress_path(folder, path, sizeof path));
    CHECK(!progress_load(path, &back) && progress_total(&back) == 0); /* none yet */
    memset(&p, 0, sizeof p);
    (void)progress_earn(&p, 2, 3);
    CHECK(progress_save(path, &p) && progress_load(path, &back) && back.stars[2] == 3); /* its folders were made */
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777u) == 0600u);
    (void)progress_earn(&p, 4, 1);
    CHECK(progress_save(path, &p) && progress_load(path, &back) && progress_total(&back) == 4);
    snprintf(other, sizeof other, "%s/elsewhere", folder);
    CHECK(unlink(path) == 0 && symlink(other, path) == 0);
    CHECK(!progress_load(path, &back));                   /* a link is not read through */
    CHECK(progress_save(path, &p) && lstat(other, &st) != 0); /* nor written through: the link itself is replaced */
    CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode));
    CHECK(unlink(path) == 0 && mkdir(path, 0700) == 0 && !progress_load(path, &back) && !progress_save(path, &p));
}

int main(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(folder, sizeof folder, "%s/progress-%ld", tmp != NULL ? tmp : "/tmp", (long)getpid());
    CHECK(mkdir(folder, 0700) == 0);
    RUN(test_earning);
    RUN(test_written_and_read_back);
    RUN(test_what_is_not_the_format_is_passed_over);
    RUN(test_no_more_is_read_than_the_bound);
    RUN(test_paths);
    RUN(test_the_file);
    return check_failures != 0;
}
