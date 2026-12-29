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

static void a_third_takes_its_place(void)
{
	ask("plug the first again");
	check_text("a stick plugged in afterwards is listed", wait_listed("disk sda usb 1073741824 512 ", 1), listing);
}

int main(void)
{
	int fd = -1;

	check_start();
	the_first_stick_goes();
	a_second_comes_and_is_used(&fd);
	it_is_pulled_while_in_use(fd);
	a_third_takes_its_place();
	return check_result("hotplug");
}
