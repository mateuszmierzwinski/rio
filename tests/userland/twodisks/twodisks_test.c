// SPDX-License-Identifier: MIT
//
// Two USB disks at once (plan K10.1; Matt's bench of 2026-12-29: a drive in
// an adapter on a port, a stick behind a hub), from a program's side. Both
// are listed, each under its own name; each gets a filesystem and a file,
// written at the same time; one pulled out leaves the other's file whole;
// and a disk plugged in afterwards takes the free name with the other still
// mounted. kernel/test/twodisks_qemu_test.sh pulls and plugs when asked.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define WAIT_SECONDS 30
#define FILE_BYTES (4u << 20)

static char listing[4096];

static int listed(const char *line)
{
	int fd = open("/proc/disks", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, listing + 1, sizeof listing - 2);
	char start[160];

	if (fd >= 0)
		close(fd);
	listing[0] = '\n';
	listing[n < 0 ? 1 : n + 1] = '\0';
	snprintf(start, sizeof start, "\n%s", line);
	return strstr(listing, start) != NULL;
}

static int wait_listed(const char *line, int wanted)
{
	const struct timespec tenth = {0, 100000000};

	for (int i = 0; i < WAIT_SECONDS * 10; i++) {
		if (!!listed(line) == wanted)
			return 1;
		nanosleep(&tenth, NULL);
	}
	return 0;
}

static long say(const char *line)
{
	int fd = open("/proc/diskctl", O_WRONLY);
	long rc = fd < 0 ? -1 : write(fd, line, strlen(line));
	long have = rc == -1 ? -errno : rc;

	if (fd >= 0)
		close(fd);
	return have;
}

/* A file of FILE_BYTES whose every byte follows from `seed` and its place. */
static int write_a_file(const char *path, unsigned seed)
{
	static unsigned char block[4096];
	int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	int ok = fd >= 0;

	for (unsigned at = 0; ok && at < FILE_BYTES; at += sizeof block) {
		for (unsigned i = 0; i < sizeof block; i++)
			block[i] = (unsigned char)((at + i) * 31u + seed);
		ok = write(fd, block, sizeof block) == (long)sizeof block;
	}
	ok = ok && fsync(fd) == 0;
	if (fd >= 0)
		close(fd);
	return ok;
}

static int file_is_whole(const char *path, unsigned seed)
{
	static unsigned char block[4096];
	int fd = open(path, O_RDONLY);
	int ok = fd >= 0;

	for (unsigned at = 0; ok && at < FILE_BYTES; at += sizeof block) {
		ok = read(fd, block, sizeof block) == (long)sizeof block;
		for (unsigned i = 0; ok && i < sizeof block; i++)
			ok = block[i] == (unsigned char)((at + i) * 31u + seed);
	}
	if (fd >= 0)
		close(fd);
	return ok;
}

/* Both files written at once, by two processes. */
static void write_both_at_once(void)
{
	int status = 0;
	pid_t child = fork();

	if (child == 0)
		_exit(write_a_file("/volumes/ONE/one.bin", 1) ? 0 : 1);
	check_that("a file is written on the second", write_a_file("/volumes/TWO/two.bin", 2), errno);
	waitpid(child, &status, 0);
	check_that("and one on the first, at the same time", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);
	check_that("the first's file reads back right", file_is_whole("/volumes/ONE/one.bin", 1), 0);
	check_that("and the second's", file_is_whole("/volumes/TWO/two.bin", 2), 0);
}

int main(void)
{
	check_start();
	mkdir("/volumes", 0755);
	check_text("the disk on the port is listed", wait_listed("disk sda usb 1073741824 512 ", 1), listing);
	check_text("and the one behind the hub, under its own name", wait_listed("disk sdb usb 536870912 512 ", 1), listing);
	check_that("the first is given FAT", say("format sda vfat ONE") > 0, 0);
	check_that("the second a table", say("table sdb gpt") > 0, 0);
	check_that("and XFS", say("format sdb1 xfs TWO") > 0, 0);
	mkdir("/volumes/ONE", 0755);
	mkdir("/volumes/TWO", 0755);
	check_rc("the first mounts", mount("/dev/sda", "/volumes/ONE", "vfat", 0, NULL), 0);
	check_rc("the second mounts", mount("/dev/sdb1", "/volumes/TWO", "xfs", 0, NULL), 0);
	write_both_at_once();
	check_rc("the first is unmounted", umount("/volumes/ONE"), 0);
	printf("twodisks: pull the first\n");
	check_text("pulled out, the first goes from the list", wait_listed("disk sda ", 0), listing);
	check_text("the second stays", listed("disk sdb usb 536870912 512 gpt"), listing);
	check_that("and its file is whole", file_is_whole("/volumes/TWO/two.bin", 2), 0);
	printf("twodisks: plug a third\n");
	check_text("a disk plugged in takes the free name", wait_listed("disk sda usb 268435456 512 ", 1), listing);
	check_text("the second is still there", listed("disk sdb usb 536870912 512 gpt"), listing);
	check_that("and still writes", write_a_file("/volumes/TWO/again.bin", 3) && file_is_whole("/volumes/TWO/again.bin", 3), errno);
	return check_result("twodisks");
}
