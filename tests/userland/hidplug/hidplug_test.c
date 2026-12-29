// SPDX-License-Identifier: MIT
//
// A keyboard plugged in while the system runs (plan K10.1; Matt, 2026-12-29:
// "I cannot plug in keyboard without restart"), from a program's side. The
// machine boots with no keyboard at all: /dev/hid is there all the same; a
// keyboard plugged in is listed and its keys arrive; pulled out with a key
// held, the key comes up; and the next one plugged in works like the first.
// kernel/test/hidplug_qemu_test.sh plugs, types and pulls through the
// emulator's monitor when this asks.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

/* The kernel's struct hidinput_record (kernel/src/core/hidinput.h). */
struct hid_record {
	uint32_t kind;
	int32_t dx, dy;
	uint32_t buttons;
	uint32_t keysym;
	uint32_t down;
	int32_t wheel;
	uint32_t device;
};

#define KIND_KEY 2u
#define WAIT_SECONDS 30

static char listing[2048];

/* Whether /proc/usb lists a device that gives input. */
static int a_keyboard_is_listed(void)
{
	int fd = open("/proc/usb", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, listing, sizeof listing - 1);

	if (fd >= 0)
		close(fd);
	listing[n < 0 ? 0 : n] = '\0';
	return strstr(listing, "input") != NULL;
}

static int wait_listed(int wanted)
{
	const struct timespec tenth = {0, 100000000};

	for (int i = 0; i < WAIT_SECONDS * 10; i++) {
		if (!!a_keyboard_is_listed() == wanted)
			return 1;
		nanosleep(&tenth, NULL);
	}
	return 0;
}

static void ask(const char *what)
{
	printf("hidplug: %s\n", what);
	fflush(stdout);
}

/* Waits for key `keysym` to go the way `down` says; other records pass. */
static int key_comes(int fd, uint32_t keysym, uint32_t down)
{
	struct hid_record r[16];
	time_t until = time(NULL) + WAIT_SECONDS;

	while (time(NULL) < until) {
		struct pollfd p = {.fd = fd, .events = POLLIN};
		long n = poll(&p, 1, 500) == 1 ? read(fd, r, sizeof r) : 0;

		for (long i = 0; i < n / (long)sizeof r[0]; i++) {
			printf("record kind %u keysym %04x down %u device %u\n", r[i].kind, r[i].keysym, r[i].down, r[i].device);
			if (r[i].kind == KIND_KEY && r[i].keysym == keysym && r[i].down == down)
				return 1;
		}
	}
	return 0;
}

int main(void)
{
	int fd;

	check_start();
	check_text("no keyboard at boot", !a_keyboard_is_listed(), listing);
	fd = open("/dev/hid", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	check_that("/dev/hid is there all the same", fd >= 0, fd < 0 ? -errno : 0);
	ask("plug a keyboard");
	check_text("plugged in, it is listed", wait_listed(1), listing);
	ask("type a");
	check_that("its key goes down", key_comes(fd, 'a', 1), 0);
	check_that("and comes up", key_comes(fd, 'a', 0), 0);
	ask("hold b and pull");
	check_that("a key is held", key_comes(fd, 'b', 1), 0);
	check_that("pulled out, the key comes up by itself", key_comes(fd, 'b', 0), 0);
	check_text("and it is gone from the list", wait_listed(0), listing);
	ask("plug another");
	check_text("the next one is listed", wait_listed(1), listing);
	ask("type c");
	check_that("and its key arrives", key_comes(fd, 'c', 1), 0);
	return check_result("hidplug");
}
