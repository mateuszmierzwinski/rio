// SPDX-License-Identifier: MIT
//
// clock_gettime and the calls for a caller's own ids, asked the hard way:
// with addresses that are wrong, odd, read-only, shared with a child, or
// taken away by another thread while the call runs. minikern answers these
// calls without its kernel lock; what a program sees must not differ.
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define ROUNDS 20000

static long gettime(long clock, void *at)
{
	return syscall(SYS_clock_gettime, clock, at);
}

static int64_t ns_of(const struct timespec *t)
{
	return (int64_t)t->tv_sec * 1000000000LL + t->tv_nsec;
}

static void check_the_clocks(void)
{
	static const long plain[] = {CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_MONOTONIC_RAW, CLOCK_REALTIME_COARSE,
				     CLOCK_MONOTONIC_COARSE, CLOCK_BOOTTIME};
	struct timespec a = {-1, -1}, b, cpu;
	int forward = 1, sane = 1;
	for (unsigned i = 0; i < sizeof plain / sizeof plain[0]; i++)
		sane &= gettime(plain[i], &a) == 0 && a.tv_nsec >= 0 && a.tv_nsec < 1000000000L;
	check_that("every_plain_clock", sane, 0);
	gettime(CLOCK_MONOTONIC, &a);
	for (int i = 0; i < ROUNDS; i++) {
		gettime(CLOCK_MONOTONIC, &b);
		forward &= ns_of(&b) >= ns_of(&a);
		a = b;
	}
	check_that("monotonic_goes_forward", forward, 0);
	gettime(CLOCK_MONOTONIC, &a);
	usleep(50000);
	gettime(CLOCK_MONOTONIC, &b);
	check_that("monotonic_counts_time", ns_of(&b) - ns_of(&a) >= 50000000LL && ns_of(&b) - ns_of(&a) < 500000000LL,
		   (long)(ns_of(&b) - ns_of(&a)));
	check_rc("cpu_clock_still_answers", gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu), 0);
	check_rc("no_such_clock", gettime(1234, &a), -EINVAL);
}

static void check_addresses(void)
{
	char odd[64];
	struct timespec t;
	char *page = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	check_rc("null", gettime(CLOCK_MONOTONIC, NULL), -EFAULT);
	check_rc("kernel_address", gettime(CLOCK_MONOTONIC, (void *)0xffffffc000200000UL), -EFAULT);
	check_rc("top_of_user", gettime(CLOCK_MONOTONIC, (void *)0x3ffffffff8UL), -EFAULT);
	check_rc("odd_address", gettime(CLOCK_MONOTONIC, odd + 3), 0);
	memcpy(&t, odd + 3, sizeof t);
	check_that("odd_address_holds_a_time", t.tv_sec > 0 && t.tv_nsec >= 0 && t.tv_nsec < 1000000000L, t.tv_nsec);
	check_rc("across_two_pages", gettime(CLOCK_MONOTONIC, page + 4096 - 8), 0);
	check_rc("never_touched_page", gettime(CLOCK_MONOTONIC, page + 4096 + 64), 0);
	mprotect(page, 4096, PROT_READ);
	check_rc("read_only", gettime(CLOCK_MONOTONIC, page), -EFAULT);
	check_rc("end_in_read_only", gettime(CLOCK_MONOTONIC, page + 4096 - 8), 0 - EFAULT);
	munmap(page, 8192);
	check_rc("unmapped", gettime(CLOCK_MONOTONIC, page), -EFAULT);
}

/* After a fork the parent's and the child's pages are one until written:
 * the child's time must land in the child's copy alone. */
static void check_a_shared_page(void)
{
	struct timespec *t = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	int status = -1;
	pid_t pid;
	t->tv_sec = 7, t->tv_nsec = 7;
	pid = fork();
	if (pid == 0)
		_exit(gettime(CLOCK_MONOTONIC, t) == 0 && t->tv_sec != 7 ? 0 : 1);
	waitpid(pid, &status, 0);
	check_that("child_wrote_its_own_page", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);
	check_that("parents_page_is_as_it_was", t->tv_sec == 7 && t->tv_nsec == 7, t->tv_sec);
	munmap(t, 4096);
}

static void *at_issue;
static volatile int unmapping = 1;

/* come_and_go maps and unmaps one page, as fast as it can. */
static void *come_and_go(void *arg)
{
	(void)arg;
	while (unmapping) {
		mmap(at_issue, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
		munmap(at_issue, 4096);
	}
	return NULL;
}

/* The answer goes to memory another thread takes away meanwhile: each call
 * says 0 or EFAULT, and the machine is still there afterwards. */
static void check_memory_taken_away(void)
{
	pthread_t t;
	long ok = 0, fault = 0, other = 0;
	at_issue = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	pthread_create(&t, NULL, come_and_go, NULL);
	for (int i = 0; i < ROUNDS; i++) {
		long rc = gettime(CLOCK_MONOTONIC, at_issue);
		ok += rc == 0, fault += rc == -1 && errno == EFAULT, other += rc != 0 && !(rc == -1 && errno == EFAULT);
	}
	unmapping = 0;
	pthread_join(t, NULL);
	check_that("only_ok_or_efault", other == 0, other);
	check_that("every_call_answered", ok + fault == ROUNDS, ok);
}

static void *my_tid(void *arg)
{
	*(long *)arg = syscall(SYS_gettid);
	return NULL;
}

static void check_ids(void)
{
	pthread_t t;
	long other = 0;
	int status = -1;
	pid_t pid;
	check_that("getpid", syscall(SYS_getpid) == getpid() && getpid() > 1, getpid());
	check_that("main_tid_is_pid", syscall(SYS_gettid) == getpid(), syscall(SYS_gettid));
	pthread_create(&t, NULL, my_tid, &other);
	pthread_join(t, NULL);
	check_that("a_thread_has_its_own_tid", other > 0 && other != getpid(), other);
	pid = fork();
	if (pid == 0) {
		int ok = syscall(SYS_getpid) != getppid() && syscall(SYS_gettid) == syscall(SYS_getpid);
		if (getuid() == 0) { /* only root may become somebody else: the board's tests run as root */
			ok = ok && setgid(1234) == 0 && syscall(SYS_getgid) == 1234 && syscall(SYS_getegid) == 1234;
			ok = ok && setuid(1234) == 0 && syscall(SYS_getuid) == 1234 && syscall(SYS_geteuid) == 1234;
		}
		_exit(ok ? 0 : 1);
	}
	waitpid(pid, &status, 0);
	check_that("a_child_and_changed_ids", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);
	check_that("mine_did_not_change", syscall(SYS_getuid) == getuid() && syscall(SYS_getgid) == getgid(), getuid());
}

int main(void)
{
	check_start();
	check_the_clocks();
	check_addresses();
	check_a_shared_page();
	check_memory_taken_away();
	check_ids();
	return check_result("fastcalls");
}
