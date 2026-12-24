// SPDX-License-Identifier: MIT
//
// A file mapped, or run, after it changed is the file as it is now. The
// kernel keeps the contents of files it has read; each way a file changes
// must reach what it keeps: a write through a descriptor, a truncate, a
// rename over it, a removal and a new file of the same name, another name
// of the same file.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define DIR "/tmp/filecache_test.d"
#define A DIR "/a"
#define B DIR "/b"
#define LINK DIR "/a.link"
#define SCRIPT DIR "/s.sh"

static void put(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
	write(fd, text, strlen(text));
	close(fd);
}

/* mapped_is maps the file anew and says whether it holds exactly text. */
static int mapped_is(const char *path, const char *text)
{
	struct stat st;
	int fd = open(path, O_RDONLY), same;
	char *at;
	if (fd < 0 || fstat(fd, &st) != 0)
		return 0;
	at = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (at == MAP_FAILED)
		return 0;
	same = (size_t)st.st_size == strlen(text) && memcmp(at, text, strlen(text)) == 0 && at[strlen(text)] == 0;
	munmap(at, 4096);
	return same;
}

/* runs_as runs the script and gives its exit status. */
static int runs_as(void)
{
	int status = -1;
	pid_t pid = fork();
	if (pid == 0) {
		execl(SCRIPT, SCRIPT, (char *)NULL);
		_exit(127);
	}
	waitpid(pid, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void check_writes_reach_a_mapping(void)
{
	int fd;
	put(A, "first");
	check_that("mapped_first", mapped_is(A, "first"), 0);
	check_that("mapped_again", mapped_is(A, "first"), 0);
	fd = open(A, O_WRONLY);
	pwrite(fd, "FIRST", 5, 0); /* the same size: only the bytes say it changed */
	close(fd);
	check_that("written_in_place", mapped_is(A, "FIRST"), 0);
	put(A, "second, and longer");
	check_that("written_anew", mapped_is(A, "second, and longer"), 0);
	check_rc("truncate", truncate(A, 6), 0);
	check_that("truncated", mapped_is(A, "second"), 0);
}

static void check_names(void)
{
	put(A, "aaaa");
	put(B, "bbbb");
	check_that("a_cached", mapped_is(A, "aaaa") && mapped_is(B, "bbbb"), 0);
	check_rc("rename_over", rename(B, A), 0);
	check_that("renamed_over", mapped_is(A, "bbbb"), 0);
	check_rc("unlink", unlink(A), 0);
	put(A, "cccc");
	check_that("removed_and_made_anew", mapped_is(A, "cccc"), 0);
	check_rc("link", link(A, LINK), 0);
	check_that("other_name", mapped_is(LINK, "cccc"), 0);
	put(LINK, "dddd"); /* written through one name, mapped through the other */
	check_that("written_by_other_name", mapped_is(A, "dddd"), 0);
	unlink(LINK);
}

static void check_a_program_run_again(void)
{
	put(SCRIPT, "#!/bin/sh\nexit 3\n");
	check_that("script_first", runs_as() == 3, 0);
	check_that("script_again", runs_as() == 3, 0);
	put(SCRIPT, "#!/bin/sh\nexit 4\n");
	check_that("script_changed", runs_as() == 4, 0);
}

int main(void)
{
	check_start();
	mkdir(DIR, 0755);
	check_writes_reach_a_mapping();
	check_names();
	check_a_program_run_again();
	unlink(A);
	unlink(SCRIPT);
	rmdir(DIR);
	return check_result("filecache");
}
