// SPDX-License-Identifier: MIT
//
// USB storage that comes and goes (plan K10.1) from a program's side. The
// script that runs this (kernel/test/hotplug_qemu_test.sh) pulls and plugs
// virtual sticks when this prints a line starting "hotplug: ": a 1 GiB
// stick is there at boot and is pulled; a 512 MiB one is plugged, given a
// filesystem, mounted, and pulled with a file open on it; then the first
// comes back.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define WAIT_SECONDS 30

static char listing[4096];
static int state_says(const char *text);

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

/* Waits until the list has (or no longer has) a line starting so. */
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

static void ask(const char *what)
{
	printf("hotplug: %s\n", what);
}

/* Writes to an open file until a write or its fsync fails; the errno, or 0 after WAIT_SECONDS. */
static int write_until_it_fails(int fd)
{
	const struct timespec tenth = {0, 100000000};

	for (int i = 0; i < WAIT_SECONDS * 10; i++) {
		if (write(fd, "still here\n", 11) != 11 || fsync(fd) != 0)
			return errno;
		nanosleep(&tenth, NULL);
	}
	return 0;
}

static void the_first_stick_goes(void)
{
	check_text("the stick there at boot is listed", wait_listed("disk sda usb 1073741824 512 none removable", 1),
		   listing);
	check_that("it is given FAT over the whole of it", say("format sda vfat FIRST") > 0, 0);
	check_that("no disk was pulled in use so far", state_says("pulled-in-use 0 "), 0);
	ask("pull the first");
	check_text("pulled out, it goes from the list", wait_listed("disk sda ", 0), listing);
	check_text("and so does its volume", !listed("part sda "), listing);
}

static void a_second_comes_and_is_used(int *fd)
{
	ask("plug the second");
	check_text("another stick plugged in is listed", wait_listed("disk sda usb 536870912 512 none removable", 1),
		   listing);
	check_that("it is given a table", say("table sda gpt") > 0, 0);
	check_that("and a filesystem", say("format sda1 xfs SECOND") > 0, 0);
	check_rc("which mounts", mount("/dev/sda1", "/volumes/SECOND", "xfs", 0, NULL), 0);
	*fd = open("/volumes/SECOND/kept-open.txt", O_CREAT | O_WRONLY, 0644);
	check_that("a file is opened on it", *fd >= 0, *fd < 0 ? -errno : 0);
	check_rc("and written", write(*fd, "before the pull\n", 16), 16);
	check_rc("and made durable", fsync(*fd), 0);
}

static void it_is_pulled_while_in_use(int fd)
{
	int failed;

	ask("pull the second");
	failed = write_until_it_fails(fd);
	check_that("writes fail once it is gone", failed != 0, failed);
	check_text("it stays listed while the file is open", listed("disk sda "), listing);
	close(fd);
	check_text("and goes when the file is closed", wait_listed("disk sda ", 0), listing);
	check_rc("its mount point is free again", umount("/volumes/SECOND"), -EINVAL);
}

/* Whether /proc/diskctl has `text` in it. */
static int state_says(const char *text)
{
	static char state[512];
	int fd = open("/proc/diskctl", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, state, sizeof state - 1);

	if (fd >= 0)
		close(fd);
	state[n < 0 ? 0 : n] = '\0';
	return strstr(state, text) != NULL;
}

/* The first stick again, now with the FAT made on it at the start: it is
 * mounted by itself under /volumes by its label, a file written to it with
 * no fsync is on it after Safely remove, and it then reads as ejected. */
static void the_first_comes_back_and_is_safely_removed(void)
{
	int fd;

	check_that("the pull of a disk in use was counted", state_says("pulled-in-use 1 "), 0);
	ask("plug the first again");
	check_text("a stick plugged in afterwards is listed", wait_listed("disk sda usb 1073741824 512 ", 1), listing);
	check_text("and not mounted by being plugged in", wait_listed("part sda sda 0 2097152 vfat - - FIRST", 1), listing);
	check_rc("nothing of it is in the filesystem", open("/volumes/FIRST/KEPT.TXT", O_RDONLY), -ENOENT);
	check_that("opened by a person, it is mounted", say("mount sda") > 0, 0);
	check_text("by its label", listed("part sda sda 0 2097152 vfat mounted /volumes/FIRST"), listing);
	check_that("and opening it again is no error", say("mount sda") > 0, 0);
	check_rc("a volume there is not cannot be", say("mount sdq"), -ENOENT);
	fd = open("/volumes/FIRST/KEPT.TXT", O_CREAT | O_WRONLY | O_TRUNC, 0644);
	check_that("a file is made on it", fd >= 0, fd < 0 ? -errno : 0);
	check_rc("and written, with no fsync", write(fd, "kept by safely remove\n", 22), 22);
	check_rc("open, it refuses to be ejected", say("eject sda"), -EBUSY);
	close(fd);
	check_that("closed, it is ejected", say("eject sda") > 0, 0);
	check_text("it reads as ejected", listed("disk sda usb 1073741824 512 none ejected"), listing);
	check_text("with nothing mounted", !listed("part sda sda 0 2097152 vfat mounted"), listing);
	check_rc("the system's disk is not ejected", say("eject nvme0n1"), -EPERM);
	check_that("and no pull in use was added", state_says("pulled-in-use 1 "), 0);
}

int main(void)
{
	int fd = -1;

	check_start();
	the_first_stick_goes();
	a_second_comes_and_is_used(&fd);
	it_is_pulled_while_in_use(fd);
	the_first_comes_back_and_is_safely_removed();
	return check_result("hotplug");
}
