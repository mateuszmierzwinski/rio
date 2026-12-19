// SPDX-License-Identifier: MIT
//
// C0.1: what a driver's node must do, tried on minikern's test device
// (kernel/testdev.c, minikern.testdev): each open its own, refusals without
// side effects, blocking and polled reads, requests, mappings that outlive
// their descriptor, and the release when the last user of any kind is gone.
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define NODE "/dev/rio-test"
#define PAGE 4096
#define TESTDEV_ID _IOR('R', 1, unsigned)
#define TESTDEV_COUNTS _IOR('R', 2, struct counts)
#define TESTDEV_INTERRUPT _IO('R', 5)
#define TESTDEV_INTERRUPTS _IOR('R', 6, struct interrupts)

struct interrupts {
	unsigned checks, works, in_interrupt, real;
};

struct counts {
	unsigned open;
	unsigned released;
};

static int probe; /* held open throughout: what the counts are asked of */

static struct counts counts(void)
{
	struct counts c = {0};
	ioctl(probe, TESTDEV_COUNTS, &c);
	return c;
}

static unsigned id_of(int fd)
{
	unsigned id = 0;
	ioctl(fd, TESTDEV_ID, &id);
	return id;
}

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

static void check_node(void)
{
	struct stat st;
	struct statx sx;
	check_rc("stat", stat(NODE, &st), 0);
	check_that("is-a-character-device", S_ISCHR(st.st_mode) && (st.st_mode & 0777) == 0600, st.st_mode);
	check_that("device-number", major(st.st_rdev) == 240 && minor(st.st_rdev) == 0, (long)st.st_rdev);
	check_that("fstat-number", fstat(probe, &st) == 0 && major(st.st_rdev) == 240, (long)st.st_rdev);
	check_that("statx-number", statx(AT_FDCWD, NODE, 0, STATX_BASIC_STATS, &sx) == 0 && sx.stx_rdev_major == 240, sx.stx_rdev_major);
	check_that("null-is-1-3", stat("/dev/null", &st) == 0 && st.st_rdev == makedev(1, 3), (long)st.st_rdev);
}

static void check_opens(void)
{
	int a = open(NODE, O_RDWR), b = open(NODE, O_RDWR | O_NONBLOCK), c = open(NODE, O_RDWR);
	char got = 0;
	struct counts before = counts();
	check_that("opens-are-separate", id_of(a) != id_of(b) && id_of(b) != id_of(c), id_of(a));
	check_rc("fifth-open-is-busy", result(open(NODE, O_RDWR)), -EBUSY);
	check_that("a-refusal-releases-nothing", counts().open == before.open && counts().released == before.released, counts().released);
	write(a, "x", 1);
	check_rc("state-is-per-open", result(read(b, &got, 1)), -EAGAIN);
	int twin = dup(a);
	check_that("a-dup-shares-it", read(twin, &got, 1) == 1 && got == 'x', got);
	close(a);
	check_rc("a-dup-keeps-it-open", counts().released - before.released, 0);
	close(twin);
	check_rc("the-last-close-releases", counts().released - before.released, 1);
	close(b);
	close(c);
	int ro = open(NODE, O_RDONLY);
	check_rc("write-to-a-reader", result(write(ro, "x", 1)), -EBADF);
	close(ro);
}

static void *writes_later(void *fd)
{
	usleep(50000);
	write(*(int *)fd, "late", 4);
	return NULL;
}

static void check_transfers(void)
{
	char buf[100] = {0};
	int fd = open(NODE, O_RDWR);
	struct pollfd p = {fd, POLLIN | POLLOUT, 0};
	pthread_t t;
	check_that("poll-empty", poll(&p, 1, 0) == 1 && p.revents == POLLOUT, p.revents);
	check_rc("short-write", result(write(fd, buf, sizeof buf)), 64);
	check_that("poll-full", poll(&p, 1, 0) == 1 && p.revents == POLLIN, p.revents);
	check_rc("read-it-back", result(read(fd, buf, sizeof buf)), 64);
	pthread_create(&t, NULL, writes_later, &fd);
	check_that("a-blocked-read-is-woken", read(fd, buf, sizeof buf) == 4 && memcmp(buf, "late", 4) == 0, buf[0]);
	pthread_join(t, NULL);
	pthread_create(&t, NULL, writes_later, &fd);
	p.events = POLLIN;
	check_rc("a-poll-is-woken", poll(&p, 1, 5000), 1);
	pthread_join(t, NULL);
	check_rc("read-bad-pointer", result(read(fd, (void *)8, 4)), -EFAULT);
	check_rc("a-fault-loses-nothing", result(read(fd, buf, 4)), 4);
	check_rc("write-bad-pointer", result(write(fd, (void *)8, 4)), -EFAULT);
	check_rc("lseek", result(lseek(fd, 0, SEEK_SET)), -ESPIPE);
	close(fd);
}

static void check_requests(void)
{
	check_rc("ioctl-unknown", result(ioctl(probe, _IO('R', 99))), -ENOTTY);
	check_rc("ioctl-bad-pointer", result(ioctl(probe, TESTDEV_ID, 8)), -EFAULT);
	check_rc("ioctl-kernel-pointer", result(ioctl(probe, TESTDEV_ID, 0xffffffc000200000ul)), -EFAULT);
	check_rc("ioctl-null", result(ioctl(probe, TESTDEV_ID, 0)), -EFAULT);
}

/* An interrupt is served by a thread of the kernel that sleeps before it
 * lowers the line: once for each, however long the line stays up. */
static void check_interrupts(void)
{
	struct interrupts before = {0}, now = {0};
	int lost = 0;
	check_rc("interrupt-counts", result(ioctl(probe, TESTDEV_INTERRUPTS, &before)), 0);
	for (unsigned i = 1; i <= 20; i++) {
		ioctl(probe, TESTDEV_INTERRUPT);
		for (int waited = 0; waited < 1000; waited++) {
			ioctl(probe, TESTDEV_INTERRUPTS, &now);
			if (now.works - before.works >= i) {
				break;
			}
			usleep(1000);
		}
		lost += now.works - before.works != i;
	}
	printf("# the interrupts are %s\n", now.real ? "a device's" : "made by software");
	check_rc("interrupt-each-served-once", lost, 0);
	check_rc("interrupt-masked-until-served", (int)(now.checks - before.checks), 20);
	check_rc("interrupt-work-can-sleep", (int)now.in_interrupt, 0);
}

static int *map(int fd, int prot, off_t at)
{
	return mmap(NULL, PAGE, prot, MAP_SHARED, fd, at);
}

static void check_mappings(void)
{
	int a = open(NODE, O_RDWR), b = open(NODE, O_RDWR), ro = open(NODE, O_RDONLY), status = -1;
	int *a1 = map(a, PROT_READ | PROT_WRITE, 0), *a2 = map(a, PROT_READ | PROT_WRITE, 0);
	int *b1 = map(b, PROT_READ | PROT_WRITE, 0), *all = map(b, PROT_READ | PROT_WRITE, PAGE);
	int *all2 = map(ro, PROT_READ, PAGE);
	unsigned before = counts().released;
	check_that("mapped", a1 != MAP_FAILED && a2 != MAP_FAILED && b1 != MAP_FAILED && all != MAP_FAILED && all2 != MAP_FAILED, 0);
	check_that("a-new-page-is-zero", a1[0] == 0 && a1[1023] == 0, a1[0]);
	a1[5] = 77;
	check_that("two-mappings-one-page", a2[5] == 77, a2[5]);
	check_that("another-open-another-page", b1[5] == 0, b1[5]);
	all[0] = 1234;
	check_that("the-shared-page-is-shared", all2[0] == 1234, all2[0]);
	check_rc("map-past-the-end", map(a, PROT_READ, 2 * PAGE) == MAP_FAILED ? -errno : 0, -EINVAL);
	check_rc("write-map-of-a-reader", map(ro, PROT_READ | PROT_WRITE, 0) == MAP_FAILED ? -errno : 0, -EACCES);
	check_rc("mprotect-past-the-open", result(mprotect(all2, PAGE, PROT_READ | PROT_WRITE)), -EACCES);
	close(a);
	check_that("a-mapping-outlives-its-descriptor", a1[5] == 77 && counts().released == before, a1[5]);
	pid_t child = fork();
	if (child == 0) {
		a1[6] = a1[5] + 1;
		_exit(0);
	}
	waitpid(child, &status, 0);
	check_that("a-child-shares-the-page", status == 0 && a2[6] == 78, a2[6]);
	munmap(a1, PAGE);
	check_rc("one-mapping-left-holds-it", counts().released - before, 0);
	munmap(a2, PAGE);
	check_rc("the-last-munmap-releases", counts().released - before, 1);
	munmap(b1, PAGE);
	munmap(all, PAGE);
	munmap(all2, PAGE);
	close(b);
	close(ro);
	check_rc("everything-is-given-back", counts().open, 1);
}

/* A program that dies holding everything gives it back all the same, and a
 * user who is not the owner gets nothing at all. */
static void check_other_processes(void)
{
	int status = -1;
	pid_t child = fork();
	if (child == 0) {
		int fd = open(NODE, O_RDWR);
		int *page = map(fd, PROT_READ | PROT_WRITE, 0);
		page[0] = 1;
		raise(SIGKILL);
	}
	waitpid(child, &status, 0);
	check_rc("a-killed-holder-is-released", counts().open, 1);
	child = fork();
	if (child == 0) {
		int wrong = setgid(1000) != 0 || setuid(1000) != 0;
		wrong += result(open(NODE, O_RDWR)) != -EACCES;
		wrong += result(open(NODE, O_RDONLY)) != -EACCES;
		_exit(wrong);
	}
	waitpid(child, &status, 0);
	check_rc("another-user-is-refused", status, 0);
}

int main(void)
{
	check_start();
	probe = open(NODE, O_RDWR);
	if (probe < 0 && errno == ENOENT) {
		printf("there is no %s here\n", NODE);
		return check_result("chardev");
	}
	check_node();
	check_opens();
	check_transfers();
	check_requests();
	check_interrupts();
	check_mappings();
	check_other_processes();
	return check_result("chardev");
}
