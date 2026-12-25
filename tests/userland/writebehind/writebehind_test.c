// SPDX-License-Identifier: MIT
//
// What a program wrote is what every reader of the file gets, at once and
// from then on: the kernel keeps writes in memory and puts them on the disk
// later, and nothing a program can observe may show that.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define DIR "/tmp/writebehind_test.d"
#define F DIR "/f"
#define G DIR "/g"
#define BIG DIR "/big"
#define SCRIPT DIR "/s.sh"
#define BIG_BYTES (8 * 1024 * 1024)
#define CHUNK 65536

/* text_of reads the whole file by a descriptor of its own into buf. */
static long text_of(const char *path, char *buf, long room)
{
	int fd = open(path, O_RDONLY);
	long n = fd < 0 ? -1 : read(fd, buf, room - 1);
	close(fd);
	if (n >= 0)
		buf[n] = 0;
	return n;
}

static long size_of(const char *path)
{
	struct stat st;
	return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static void check_another_descriptor_sees_it(void)
{
	char buf[64];
	struct stat st;
	int fd = open(F, O_RDWR | O_CREAT | O_TRUNC, 0644);
	check_rc("write", write(fd, "hello, world", 12), 12);
	check_that("stat_at_once", size_of(F) == 12, size_of(F));
	check_that("fstat_at_once", fstat(fd, &st) == 0 && st.st_size == 12, st.st_size);
	check_that("read_by_another", text_of(F, buf, sizeof buf) == 12 && strcmp(buf, "hello, world") == 0, 0);
	check_rc("pwrite", pwrite(fd, "HELLO", 5, 0), 5);
	check_that("overwritten", text_of(F, buf, sizeof buf) == 12 && strcmp(buf, "HELLO, world") == 0, 0);
	check_rc("pread_past_the_end", pread(fd, buf, 10, 100), 0);
	check_rc("fsync", fsync(fd), 0);
	check_rc("fdatasync", fdatasync(fd), 0);
	check_that("after_fsync", text_of(F, buf, sizeof buf) == 12 && strcmp(buf, "HELLO, world") == 0, 0);
	close(fd);
	check_that("after_close", text_of(F, buf, sizeof buf) == 12 && strcmp(buf, "HELLO, world") == 0, 0);
}

static void check_appends_and_lengths(void)
{
	char buf[64];
	int a = open(F, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644), b = open(F, O_WRONLY | O_APPEND);
	write(a, "one,", 4);
	write(b, "two,", 4);
	write(a, "three", 5);
	check_that("appends_interleave", text_of(F, buf, sizeof buf) == 13 && strcmp(buf, "one,two,three") == 0, 0);
	check_rc("seek_end", lseek(a, 0, SEEK_END), 13);
	check_rc("ftruncate_shorter", ftruncate(a, 3), 0);
	check_that("cut", text_of(F, buf, sizeof buf) == 3 && strcmp(buf, "one") == 0, size_of(F));
	check_rc("ftruncate_longer", ftruncate(a, 8), 0);
	check_that("grown_with_zeroes", text_of(F, buf, sizeof buf) == 8 && memcmp(buf, "one\0\0\0\0\0", 8) == 0, size_of(F));
	check_rc("truncate_by_path", truncate(F, 2), 0);
	write(b, "!", 1);
	check_that("append_after_a_cut_by_path", text_of(F, buf, sizeof buf) == 3 && strcmp(buf, "on!") == 0, size_of(F));
	close(a);
	close(b);
	a = open(F, O_WRONLY | O_TRUNC);
	check_that("opened_to_truncate", size_of(F) == 0 && text_of(F, buf, sizeof buf) == 0, size_of(F));
	close(a);
}

static void check_a_hole(void)
{
	char buf[16];
	int fd = open(F, O_RDWR | O_CREAT | O_TRUNC, 0644);
	check_rc("write_far", pwrite(fd, "end", 3, 1024 * 1024), 3);
	check_that("length_with_a_hole", size_of(F) == 1024 * 1024 + 3, size_of(F));
	check_that("hole_is_zeroes", pread(fd, buf, 16, 500000) == 16 && buf[0] == 0 && buf[15] == 0, buf[0]);
	check_that("past_the_hole", pread(fd, buf, 3, 1024 * 1024) == 3 && memcmp(buf, "end", 3) == 0, buf[0]);
	close(fd);
	sync();
	fd = open(F, O_RDONLY);
	check_that("hole_after_sync", pread(fd, buf, 16, 500000) == 16 && buf[0] == 0 &&
					      pread(fd, buf, 3, 1024 * 1024) == 3 && memcmp(buf, "end", 3) == 0, buf[0]);
	close(fd);
}

/* pattern fills a chunk with bytes that depend on where in the file it is. */
static void pattern(uint8_t *chunk, long at)
{
	for (long i = 0; i < CHUNK; i++)
		chunk[i] = (uint8_t)((at + i) * 2654435761u >> 24);
}

/* big_is_right reads BIG whole by a new descriptor and compares. */
static int big_is_right(void)
{
	static uint8_t want[CHUNK], got[CHUNK];
	int fd = open(BIG, O_RDONLY), ok = fd >= 0;
	for (long at = 0; ok && at < BIG_BYTES; at += CHUNK) {
		pattern(want, at);
		ok = read(fd, got, CHUNK) == CHUNK && memcmp(want, got, CHUNK) == 0;
	}
	ok = ok && read(fd, got, 1) == 0;
	close(fd);
	return ok;
}

static void check_a_large_file(void)
{
	static uint8_t chunk[CHUNK];
	int fd = open(BIG, O_WRONLY | O_CREAT | O_TRUNC, 0644), ok = fd >= 0;
	for (long at = 0; ok && at < BIG_BYTES; at += CHUNK) {
		pattern(chunk, at);
		ok = write(fd, chunk, CHUNK) == CHUNK;
	}
	check_that("large_written", ok, errno);
	check_that("large_read_while_open", big_is_right(), 0);
	close(fd);
	check_that("large_read_after_close", big_is_right(), 0);
	sync();
	check_that("large_read_after_sync", big_is_right() && size_of(BIG) == BIG_BYTES, size_of(BIG));
	unlink(BIG);
}

static int runs_as(const char *path)
{
	int status = -1;
	pid_t pid = fork();
	if (pid == 0) {
		execl(path, path, (char *)NULL);
		_exit(127);
	}
	waitpid(pid, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void check_run_and_mapped_straight_after(void)
{
	static const char first[] = "#!/bin/sh\nexit 7\n", second[] = "#!/bin/sh\nexit 9\n";
	int fd = open(SCRIPT, O_WRONLY | O_CREAT | O_TRUNC, 0755);
	char *at;
	write(fd, first, sizeof first - 1);
	close(fd);
	check_that("run_straight_after", runs_as(SCRIPT) == 7, runs_as(SCRIPT));
	fd = open(SCRIPT, O_RDWR);
	pwrite(fd, second, sizeof second - 1, 0);
	at = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
	check_that("mapped_while_open", at != MAP_FAILED && memcmp(at, second, sizeof second - 1) == 0, errno);
	if (at != MAP_FAILED)
		munmap(at, 4096);
	close(fd);
	check_that("run_after_a_rewrite", runs_as(SCRIPT) == 9, runs_as(SCRIPT));
}

static void check_names(void)
{
	char buf[64];
	int fd = open(F, O_RDWR | O_CREAT | O_TRUNC, 0644);
	write(fd, "first", 5);
	check_rc("link", link(F, G), 0);
	write(fd, "+more", 5);
	check_that("other_name_sees_it", text_of(G, buf, sizeof buf) == 10 && strcmp(buf, "first+more") == 0, size_of(G));
	check_rc("unlink_one_name", unlink(F), 0);
	write(fd, "!", 1);
	close(fd);
	check_that("kept_under_the_other", text_of(G, buf, sizeof buf) == 11 && strcmp(buf, "first+more!") == 0, size_of(G));
	check_rc("rename", rename(G, F), 0);
	check_that("renamed", text_of(F, buf, sizeof buf) == 11 && size_of(G) == -1, size_of(F));
	fd = open(F, O_RDWR);
	check_rc("unlink_while_open", unlink(F), 0);
	check_rc("write_to_the_removed", pwrite(fd, "X", 1, 0), 1);
	check_that("read_from_the_removed", pread(fd, buf, 5, 0) == 5 && memcmp(buf, "Xirst", 5) == 0, buf[0]);
	close(fd);
	check_that("stays_removed", size_of(F) == -1, size_of(F));
	fd = open(F, O_RDWR | O_CREAT, 0644);
	check_that("a_new_file_is_empty", fd >= 0 && size_of(F) == 0 && read(fd, buf, 5) == 0, size_of(F));
	close(fd);
}

static void check_many_small_files(void)
{
	char name[64], buf[32];
	int ok = 1;
	for (int i = 0; i < 100; i++) {
		int fd;
		snprintf(name, sizeof name, DIR "/small-%03d", i);
		fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		ok = ok && fd >= 0 && write(fd, name, strlen(name)) == (long)strlen(name);
		close(fd);
	}
	for (int i = 0; i < 100; i++) {
		snprintf(name, sizeof name, DIR "/small-%03d", i);
		ok = ok && text_of(name, buf, sizeof buf) == 31 && strncmp(buf, name, 31) == 0;
		ok = ok && unlink(name) == 0;
	}
	check_that("a_hundred_small_files", ok, errno);
}

int main(void)
{
	check_start();
	system("rm -rf " DIR);
	mkdir(DIR, 0755);
	check_another_descriptor_sees_it();
	check_appends_and_lengths();
	check_a_hole();
	check_a_large_file();
	check_run_and_mapped_straight_after();
	check_names();
	check_many_small_files();
	system("rm -rf " DIR);
	return check_result("writebehind");
}
