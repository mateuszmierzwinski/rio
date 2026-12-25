// SPDX-License-Identifier: MIT
//
// clock_gettime and the calls for a caller's own ids, asked the hard way:
// with addresses that are wrong, odd, read-only, shared with a child, or
// taken away by another thread while the call runs. minikern answers these
// calls without its kernel lock; what a program sees must not differ.
//
// And futex wakes: one that finds nobody is answered the same way, so a wake
// must still reach a waiter that is there (two threads hand a word back and
// forth), one that was moved by a requeue, and a process's seccomp filter
// must still be the one to answer for a call it refuses.
#define _GNU_SOURCE
#include <errno.h>
#include <linux/filter.h>
#include <linux/futex.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <sys/prctl.h>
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
	check_that("odd_address_holds_a_time", t.tv_sec >= 0 && t.tv_nsec >= 0 && t.tv_nsec < 1000000000L, t.tv_nsec);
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
	check_that("getpid", syscall(SYS_getpid) == getpid() && getpid() > 0, getpid());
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

static long futex(void *word, int op, uint32_t val, const struct timespec *ts, void *word2)
{
	return syscall(SYS_futex, word, op, val, ts, word2, 0);
}

#define HANDOVERS 20000
static _Atomic uint32_t turn;
static _Atomic int waits_that_timed_out;

/* Waits for its turn, takes it, gives the other one theirs: a wake lost
 * anywhere shows as a wait that ran into its five seconds. */
static void *hand_over(void *arg)
{
	uint32_t mine = (uint32_t)(uintptr_t)arg;
	const struct timespec patience = {5, 0};
	for (int i = 0; i < HANDOVERS; i++) {
		uint32_t now;
		while ((now = atomic_load(&turn)) != mine) {
			if (futex(&turn, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, now, &patience, NULL) != 0 && errno == ETIMEDOUT)
				atomic_fetch_add(&waits_that_timed_out, 1);
		}
		atomic_store(&turn, mine ^ 1u);
		futex(&turn, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, NULL, NULL);
	}
	return NULL;
}

static _Atomic uint32_t first_word, second_word;

static void *wait_on_the_first(void *arg)
{
	const struct timespec patience = {5, 0};
	*(long *)arg = futex(&first_word, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, 0, &patience, NULL);
	return NULL;
}

static void check_futex_wakes(void)
{
	pthread_t a, b;
	uint32_t lonely = 0;
	long waited = -1, moved, woken;
	check_that("wake_of_nobody", futex(&lonely, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, NULL, NULL) == 0, errno);
	check_that("wake_of_nobody_shared", futex(&lonely, FUTEX_WAKE, 1, NULL, NULL) == 0, errno);
	check_that("wake_at_no_address", futex(NULL, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, NULL, NULL) == -1 && errno == EFAULT, errno);
	check_that("wake_at_an_odd_address",
		   futex((char *)&lonely + 1, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, NULL, NULL) == -1 && errno == EINVAL, errno);
	pthread_create(&a, NULL, hand_over, (void *)(uintptr_t)0);
	pthread_create(&b, NULL, hand_over, (void *)(uintptr_t)1);
	pthread_join(a, NULL);
	pthread_join(b, NULL);
	check_that("no_wake_was_lost", atomic_load(&waits_that_timed_out) == 0, atomic_load(&waits_that_timed_out));
	pthread_create(&a, NULL, wait_on_the_first, &waited);
	usleep(200000); /* asleep on the first word by now */
	moved = futex(&first_word, FUTEX_REQUEUE | FUTEX_PRIVATE_FLAG, 0, (void *)(uintptr_t)1, &second_word);
	woken = futex(&second_word, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, NULL, NULL);
	pthread_join(a, NULL);
	check_that("a_moved_waiter_is_woken", moved == 1 && woken == 1 && waited == 0, moved * 10 + woken);
}

/* A wait on a word that no longer holds what was expected says EAGAIN (the
 * kernel answers that one without its lock too), a wait on memory that is
 * not there EFAULT, and with the memory coming and going under it each wait
 * says one of the two and nothing else. The word is 0 whenever it is there,
 * and 7 is expected, so no wait ever sleeps. */
static void check_futex_waits_not_needed(void)
{
	pthread_t t;
	uint32_t word = 5;
	long again = 0, fault = 0, other = 0;
	check_that("wait_on_a_changed_word", futex(&word, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, 4, NULL, NULL) == -1 && errno == EAGAIN, errno);
	check_that("wait_on_a_changed_word_shared", futex(&word, FUTEX_WAIT, 4, NULL, NULL) == -1 && errno == EAGAIN, errno);
	void *gone = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	munmap(gone, 4096);
	check_that("wait_on_no_memory", futex(gone, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, 7, NULL, NULL) == -1 && errno == EFAULT, errno);
	/* Mapped while the thread is made: its stack must not be given this page. */
	at_issue = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	unmapping = 1;
	pthread_create(&t, NULL, come_and_go, NULL);
	for (int i = 0; i < ROUNDS; i++) {
		long rc = futex(at_issue, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, 7, NULL, NULL);
		again += rc == -1 && errno == EAGAIN, fault += rc == -1 && errno == EFAULT;
		other += !(rc == -1 && (errno == EAGAIN || errno == EFAULT));
	}
	unmapping = 0;
	pthread_join(t, NULL);
	check_that("only_eagain_or_efault", other == 0 && again + fault == ROUNDS, other);
}

#define REFUSED_WITH 77

/* In a child: a filter that refuses getpid and futex with an errno of its
 * own. The short way must not answer for it. */
static int refused_by_its_filter(void)
{
	struct sock_filter f[] = {
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_getpid, 1, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_futex, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | REFUSED_WITH),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = {sizeof f / sizeof f[0], f};
	uint32_t word = 0;
	long tid = syscall(SYS_gettid);
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 || syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog) != 0)
		return 2;
	if (syscall(SYS_getpid) != -1 || errno != REFUSED_WITH)
		return 3;
	if (futex(&word, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, NULL, NULL) != -1 || errno != REFUSED_WITH)
		return 4;
	return syscall(SYS_gettid) == tid ? 0 : 5; /* and what it allows still answers */
}

static void check_a_filter_is_asked(void)
{
	int status = -1;
	pid_t pid = fork();
	if (pid == 0)
		_exit(refused_by_its_filter());
	waitpid(pid, &status, 0);
	check_that("a_filter_refuses_on_the_short_way_too", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);
}

int main(void)
{
	check_start();
	check_the_clocks();
	check_addresses();
	check_a_shared_page();
	check_memory_taken_away();
	check_ids();
	check_futex_wakes();
	check_futex_waits_not_needed();
	check_a_filter_is_asked();
	return check_result("fastcalls");
}
