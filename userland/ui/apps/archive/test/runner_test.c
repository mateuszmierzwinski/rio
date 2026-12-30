#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "runner.h"

/* What a child wrote, on each of its two ways out. */
struct heard {
    char out[4096], err[4096];
    size_t outs, errs;
};

static void hear_out(void *ctx, const char *bytes, size_t n) {
    struct heard *h = ctx;
    n = h->outs + n < sizeof h->out ? n : sizeof h->out - 1u - h->outs;
    memcpy(h->out + h->outs, bytes, n);
    h->outs += n;
}

static void hear_err(void *ctx, const char *bytes, size_t n) {
    struct heard *h = ctx;
    n = h->errs + n < sizeof h->err ? n : sizeof h->err - 1u - h->errs;
    memcpy(h->err + h->errs, bytes, n);
    h->errs += n;
}

/* Runs the words to their end; what was heard, and the code. -1 when nothing started. */
static int run(char *const words[], int out_file, struct heard *h) {
    const struct runner_sink sink = {hear_out, hear_err, h};
    struct runner r;
    memset(h, 0, sizeof *h);
    if (runner_start(&r, words, out_file) != 0) {
        return -1;
    }
    while (runner_step(&r, 100, &sink)) {
    }
    CHECK(!r.running && r.out_fd == -1 && r.err_fd == -1);
    return runner_code(&r);
}

static void test_output_comes_back(void) {
    char *words[] = {"/bin/echo", "hello", "two words", "-n*", NULL};
    struct heard h;
    CHECK(run(words, -1, &h) == 0);
    CHECK(strcmp(h.out, "hello two words -n*\n") == 0 && h.errs == 0); /* no shell read the star */
}

static void test_errors_come_back_with_the_code(void) {
    char *cat[] = {"/bin/cat", "/no/such/file", NULL}, *fails[] = {"/bin/false", NULL};
    struct heard h;
    CHECK(run(cat, -1, &h) == 1);
    CHECK(h.outs == 0 && strstr(h.err, "/no/such/file") != NULL);
    CHECK(run(fails, -1, &h) == 1 && h.outs == 0 && h.errs == 0);
}

static void test_no_such_program(void) {
    char *words[] = {"/no/such/tool", "x", NULL}, *by_name[] = {"echo", "found along PATH", NULL};
    struct heard h;
    struct runner r = {0};
    errno = 0;
    CHECK(run(words, -1, &h) == -1 && errno == ENOENT);
    CHECK(run(by_name, -1, &h) == -1); /* a bare name is not looked for */
    CHECK(!runner_step(&r, 0, NULL));  /* a runner that never started has nothing to wait for */
}

static void test_standard_input_is_empty(void) {
    char *words[] = {"/bin/cat", NULL};
    struct heard h;
    CHECK(run(words, -1, &h) == 0 && h.outs == 0);
}

static void test_output_into_a_file(void) {
    char path[512], *words[] = {"/bin/echo", "into the file", NULL};
    char read_back[64] = "";
    struct heard h;
    FILE *file;
    int fd;
    snprintf(path, sizeof path, "%s/runner-out-%d", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp", (int)getpid());
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    CHECK(fd >= 0 && run(words, fd, &h) == 0 && h.outs == 0);
    file = fopen(path, "r");
    CHECK(file != NULL && fgets(read_back, sizeof read_back, file) != NULL && strcmp(read_back, "into the file\n") == 0);
    if (file != NULL) {
        fclose(file);
    }
}

static void test_cancelling_ends_the_child(void) {
    char *words[] = {"/bin/sleep", "600", NULL};
    struct runner r;
    time_t began = time(NULL);
    CHECK(runner_start(&r, words, -1) == 0);
    CHECK(runner_step(&r, 50, NULL) && r.running);
    runner_cancel(&r);
    while (runner_step(&r, 50, NULL)) {
    }
    CHECK(r.cancelled && runner_code(&r) == RUNNER_KILLED + SIGTERM && time(NULL) - began < 30);
    runner_cancel(&r); /* an ended child is not signalled again */
    CHECK(!runner_step(&r, 0, NULL));
}

static void test_much_output_is_all_heard(void) {
    char *words[] = {"/bin/cat", "/proc/self/status", "/proc/self/status", "/proc/self/status", NULL};
    struct heard h;
    CHECK(run(words, -1, &h) == 0 && h.outs > 1000u && strstr(h.out, "Name:\tcat") != NULL);
}

int main(void) {
    RUN(test_output_comes_back);
    RUN(test_errors_come_back_with_the_code);
    RUN(test_no_such_program);
    RUN(test_standard_input_is_empty);
    RUN(test_output_into_a_file);
    RUN(test_cancelling_ends_the_child);
    RUN(test_much_output_is_all_heard);
    return check_failures != 0;
}
