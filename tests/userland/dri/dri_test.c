// SPDX-License-Identifier: MIT
//
// C6.1: the GPU's device nodes, asked as libdrm asks (refs/linux-oracle/
// mesa-files.txt): found in /dev/dri, their numbers, opened side by side, and
// the errors of requests nobody has. Runs on Linux with a GPU as well.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define CARD "/dev/dri/card0"
#define RENDER "/dev/dri/renderD128"
#define UNUSED_DRM_REQUEST _IO('d', 0x3e) /* a hole in DRM's own numbers */

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

static void check_listing(void)
{
	int card = 0, render = 0;
	DIR *d = opendir("/dev/dri");
	for (struct dirent *e; d != NULL && (e = readdir(d)) != NULL;) {
		card += strcmp(e->d_name, "card0") == 0 && e->d_type == DT_CHR;
		render += strcmp(e->d_name, "renderD128") == 0 && e->d_type == DT_CHR;
	}
	if (d != NULL) {
		closedir(d);
	}
	check_rc("card0-is-listed", card, 1);
	check_rc("renderD128-is-listed", render, 1);
}

static void check_node(const char *path, unsigned want)
{
	struct stat st = {0}, open_st = {0};
	int fd = open(path, O_RDWR | O_CLOEXEC), second = open(path, O_RDWR | O_CLOEXEC);
	struct pollfd p = {.fd = fd, .events = POLLIN};
	printf("# %s\n", path);
	check_rc("stat", result(stat(path, &st)), 0);
	check_that("character-device", S_ISCHR(st.st_mode), st.st_mode);
	check_that("number", major(st.st_rdev) == 226 && minor(st.st_rdev) == want, (long)st.st_rdev);
	check_that("opens", fd >= 0, result(fd));
	check_that("opens-again-beside-it", second >= 0 && second != fd, result(second));
	check_that("fstat-agrees", fstat(fd, &open_st) == 0 && open_st.st_rdev == st.st_rdev, (long)open_st.st_rdev);
	check_rc("unknown-drm-request", result(ioctl(fd, UNUSED_DRM_REQUEST, 0)), -EINVAL);
	check_rc("request-of-another-kind", result(ioctl(fd, _IO('R', 1), 0)), -ENOTTY);
	check_rc("no-event-waits", poll(&p, 1, 0), 0);
	check_rc("first-closes", result(close(fd)), 0);
	check_rc("second-outlives-it", result(ioctl(second, _IO('R', 1), 0)), -ENOTTY);
	close(second);
}

int main(void)
{
	check_start();
	if (access(CARD, F_OK) != 0 && errno == ENOENT) {
		printf("there is no %s here\n", CARD);
		return check_result("dri");
	}
	check_listing();
	check_node(CARD, 0);
	check_node(RENDER, 128);
	return check_result("dri");
}
