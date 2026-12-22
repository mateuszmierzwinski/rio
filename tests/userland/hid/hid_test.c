// SPDX-License-Identifier: MIT
//
// /dev/hid (plan E4.5) from a program's side: one holder at a time, whole
// records only, EAGAIN when there is nothing, and then what the emulator's
// keyboard and mouse were made to do (kernel/test/hid_qemu_test.sh types
// "a", "B" (shift-b) and Return, moves the mouse 10 right and 5 up, clicks
// the left button and turns the wheel once, after this prints "ready").
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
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

#define KIND_POINTER 1u
#define KIND_KEY 2u
#define SHIFT_L 0xffe1u
#define RETURN 0xff0du
#define WAIT_SECONDS 30

/* The key events wanted, in order; others may come between. */
static const struct {
	uint32_t keysym;
	uint32_t down;
} wanted[] = {{'a', 1}, {'a', 0}, {SHIFT_L, 1}, {'B', 1}, {RETURN, 1}, {RETURN, 0}};

static struct {
	unsigned next_key;
	int b_up, shift_up;
	long dx, dy;
	int clicked, released, wheel;
} seen;

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

static void take_key(const struct hid_record *r)
{
	if (seen.next_key < sizeof wanted / sizeof wanted[0] && r->keysym == wanted[seen.next_key].keysym &&
	    r->down == wanted[seen.next_key].down)
		seen.next_key++;
	seen.b_up |= r->keysym == 'B' && r->down == 0;
	seen.shift_up |= r->keysym == SHIFT_L && r->down == 0;
}

static void take_pointer(const struct hid_record *r)
{
	seen.dx += r->dx;
	seen.dy += r->dy;
	seen.clicked |= r->buttons == 1u;
	seen.released |= seen.clicked && r->buttons == 0u;
	seen.wheel |= r->wheel != 0;
}

static int all_seen(void)
{
	return seen.next_key == sizeof wanted / sizeof wanted[0] && seen.b_up && seen.shift_up &&
	       seen.dx == 10 && seen.dy == -5 && seen.released && seen.wheel;
}

static void take(const struct hid_record *r, long bytes)
{
	for (long i = 0; i < bytes / (long)sizeof *r; i++) {
		printf("record kind %u keysym %04x down %u dx %d dy %d buttons %u wheel %d device %u\n",
		       r[i].kind, r[i].keysym, r[i].down, r[i].dx, r[i].dy, r[i].buttons, r[i].wheel, r[i].device);
		if (r[i].kind == KIND_KEY)
			take_key(&r[i]);
		else if (r[i].kind == KIND_POINTER)
			take_pointer(&r[i]);
	}
}

/* Records until everything wanted came, or WAIT_SECONDS. */
static void read_until_seen(int fd)
{
	struct hid_record r[16];
	time_t until = time(NULL) + WAIT_SECONDS;
	while (!all_seen() && time(NULL) < until) {
		struct pollfd p = {.fd = fd, .events = POLLIN};
		if (poll(&p, 1, 1000) == 1) {
			long n = read(fd, r, sizeof r);
			check_that("whole records", n > 0 && n % (long)sizeof r[0] == 0, n);
			if (n > 0)
				take(r, n);
		}
	}
}

/* What the device answers before anything happens. */
static int check_the_node(void)
{
	char small[16];
	int fd = open("/dev/hid", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	check_that("open", fd >= 0, result(fd));
	check_rc("second holder", open("/dev/hid", O_RDONLY | O_CLOEXEC), -EBUSY);
	check_rc("too small for a record", read(fd, small, sizeof small), -EINVAL);
	check_rc("nothing yet", read(fd, &(struct hid_record){0}, sizeof(struct hid_record)), -EAGAIN);
	return fd;
}

int main(void)
{
	int fd;
	check_start();
	fd = check_the_node();
	if (fd < 0)
		return check_result("hid");
	printf("hid_test: ready\n");
	read_until_seen(fd);
	check_that("keys in order", seen.next_key == sizeof wanted / sizeof wanted[0], (long)seen.next_key);
	check_that("B let go as B", seen.b_up, 0);
	check_that("shift let go", seen.shift_up, 0);
	check_that("moved right 10", seen.dx == 10, seen.dx);
	check_that("moved up 5", seen.dy == -5, seen.dy);
	check_that("left clicked and let go", seen.clicked && seen.released, seen.clicked);
	check_that("wheel", seen.wheel, 0);
	close(fd);
	fd = open("/dev/hid", O_RDONLY | O_CLOEXEC);
	check_that("open again after close", fd >= 0, result(fd));
	return check_result("hid");
}
