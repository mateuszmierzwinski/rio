// SPDX-License-Identifier: MIT
//
// B2.3: the signal contract a libc and its programs rely on: masks and
// pending sets, what a handler is told, alternate stacks, restarted and
// interrupted calls, signals aimed at one thread, and the two things musl
// builds on them (thread cancellation and the set*id broadcast).
#define _GNU_SOURCE
#include <pthread.h>
#include <setjmp.h>
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

static atomic_int hits, nested, depth, deepest;
static siginfo_t info;
static pthread_t handled_by;
static void *handler_sp;

static void on_signal(int signo, siginfo_t *si, void *ctx)
{
	int here = ++depth;
	(void)ctx;
	info = *si;
	handled_by = pthread_self();
	handler_sp = &here;
	deepest = here > deepest ? here : deepest;
	hits++;
	if (nested != 0) {
		raise(atomic_exchange(&nested, 0)); /* once */
	}
	depth--;
	(void)signo;
}

/* handle installs on_signal with flags, blocking `also` while it runs. */
static void handle(int signo, int flags, int also)
{
	struct sigaction sa = {.sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | flags};
	sigemptyset(&sa.sa_mask);
	if (also != 0) {
		sigaddset(&sa.sa_mask, also);
	}
	sigaction(signo, &sa, NULL);
	hits = depth = deepest = 0;
}

static void mask(int how, int signo)
{
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, signo);
	pthread_sigmask(how, &set, NULL);
}

static void check_info_and_masks(void)
{
	sigset_t pending;
	handle(SIGUSR1, 0, 0);
	raise(SIGUSR1);
	check_that("raise-delivers-at-once", hits == 1 && info.si_signo == SIGUSR1, hits);
	check_that("raise-code-is-tkill", info.si_code == SI_TKILL, info.si_code);
	kill(getpid(), SIGUSR1);
	check_that("kill-code-and-pid", info.si_code == SI_USER && info.si_pid == getpid(), info.si_code);
	mask(SIG_BLOCK, SIGUSR1);
	hits = 0;
	raise(SIGUSR1);
	raise(SIGUSR1);
	sigpending(&pending);
	check_that("blocked-stays-pending", hits == 0 && sigismember(&pending, SIGUSR1) == 1, hits);
	mask(SIG_UNBLOCK, SIGUSR1);
	check_that("unblocked-arrives-once", hits == 1, hits);
	sigpending(&pending);
	check_that("no-longer-pending", sigismember(&pending, SIGUSR1) == 0, 0);
}

static void check_nesting(void)
{
	nested = SIGUSR1;
	handle(SIGUSR1, 0, 0);
	raise(SIGUSR1);
	check_that("same-signal-waits-for-return", hits == 2 && deepest == 1, deepest);
	handle(SIGUSR2, 0, 0);
	handle(SIGUSR1, 0, SIGUSR2);
	nested = SIGUSR2;
	raise(SIGUSR1);
	check_that("sa-mask-defers-the-other", hits == 2 && deepest == 1, deepest);
	handle(SIGUSR1, 0, 0);
	nested = SIGUSR2;
	raise(SIGUSR1);
	check_that("other-signal-nests", hits == 2 && deepest == 2, deepest);
}

static void check_dispositions(void)
{
	struct sigaction sa = {.sa_handler = SIG_IGN}, old;
	handle(SIGUSR1, SA_RESETHAND, 0);
	raise(SIGUSR1);
	sigaction(SIGUSR1, NULL, &old);
	check_that("resethand-resets", hits == 1 && old.sa_handler == SIG_DFL, hits);
	sigaction(SIGUSR1, &sa, NULL);
	check_rc("ignored-is-harmless", raise(SIGUSR1), 0);
	handle(SIGUSR1, 0, SIGUSR2);
	sigaction(SIGUSR1, NULL, &old);
	check_that("sigaction-reads-back", old.sa_sigaction == on_signal && (old.sa_flags & SA_SIGINFO) != 0 &&
		   sigismember(&old.sa_mask, SIGUSR2) == 1, old.sa_flags);
	check_rc("kill-cannot-be-caught", sigaction(SIGKILL, &sa, NULL), -EINVAL);
	check_rc("stop-cannot-be-caught", sigaction(SIGSTOP, &sa, NULL), -EINVAL);
	pid_t child = fork();
	if (child == 0) {
		signal(SIGTERM, SIG_DFL);
		raise(SIGTERM);
		_exit(0);
	}
	int status = 0;
	waitpid(child, &status, 0);
	check_that("default-ends-the-process", WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM, status);
}

static void check_alternate_stack(void)
{
	size_t size = 65536;
	char *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	stack_t ss = {.ss_sp = mem, .ss_size = size}, old, small = {.ss_sp = mem, .ss_size = 64};
	check_rc("sigaltstack-set", sigaltstack(&ss, NULL), 0);
	check_rc("sigaltstack-too-small", sigaltstack(&small, NULL), -ENOMEM);
	sigaltstack(NULL, &old);
	check_that("sigaltstack-reads-back", old.ss_sp == mem && old.ss_size == size && old.ss_flags == 0, old.ss_flags);
	handle(SIGUSR1, SA_ONSTACK, 0);
	raise(SIGUSR1);
	check_that("onstack-handler-runs-there", (char *)handler_sp > mem && (char *)handler_sp < mem + size, hits);
	handle(SIGUSR1, 0, 0);
	raise(SIGUSR1);
	check_that("without-the-flag-it-does-not", (char *)handler_sp < mem || (char *)handler_sp > mem + size, hits);
	ss.ss_flags = SS_DISABLE;
	sigaltstack(&ss, NULL);
	sigaltstack(NULL, &old);
	check_that("sigaltstack-disabled", (old.ss_flags & SS_DISABLE) != 0, old.ss_flags);
}

static sigjmp_buf back;

static void on_fault(int signo, siginfo_t *si, void *ctx)
{
	(void)signo;
	(void)ctx;
	info = *si;
	siglongjmp(back, 1);
}

static void check_faults(void)
{
	struct sigaction sa = {.sa_sigaction = on_fault, .sa_flags = SA_SIGINFO};
	char *ro = mmap(NULL, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	sigaction(SIGSEGV, &sa, NULL);
	if (sigsetjmp(back, 1) == 0) {
		*(volatile char *)0x10 = 1;
	}
	check_that("fault-address-and-code", info.si_addr == (void *)0x10 && info.si_code == SEGV_MAPERR, info.si_code);
	if (sigsetjmp(back, 1) == 0) {
		*(volatile char *)(ro + 8) = 1;
	}
	check_that("fault-on-read-only", info.si_addr == ro + 8 && info.si_code == SEGV_ACCERR, info.si_code);
	sigset_t now;
	pthread_sigmask(SIG_SETMASK, NULL, &now);
	check_that("siglongjmp-restores-the-mask", sigismember(&now, SIGSEGV) == 0, 0);
	signal(SIGSEGV, SIG_DFL);
}

struct reader {
	int fd;
	long rc;
	atomic_int started;
};

static void *read_one(void *arg)
{
	struct reader *r = arg;
	char c;
	r->started = 1;
	ssize_t n = read(r->fd, &c, 1);
	r->rc = n == -1 ? -errno : n;
	return NULL;
}

/* A reader blocked on a pipe is signalled, then the byte is written: with
 * SA_RESTART the read goes on and gets it, without it the read is over. */
static long interrupted_read(int flags)
{
	int ends[2];
	pthread_t t;
	struct reader r = {0};
	pipe(ends);
	r.fd = ends[0];
	handle(SIGUSR1, flags, 0);
	pthread_create(&t, NULL, read_one, &r);
	while (r.started == 0) {
		sched_yield();
	}
	usleep(50000);
	pthread_kill(t, SIGUSR1);
	usleep(50000);
	write(ends[1], "x", 1);
	pthread_join(t, NULL);
	check_that("signal-ran-on-the-reader", hits == 1 && pthread_equal(handled_by, t), hits);
	close(ends[0]);
	close(ends[1]);
	return r.rc;
}

static void *signal_main(void *arg)
{
	usleep(50000);
	pthread_kill(*(pthread_t *)arg, SIGUSR1);
	return NULL;
}

static void check_interrupted_calls(void)
{
	struct timespec long_sleep = {5, 0}, left = {0, 0};
	pthread_t me = pthread_self(), t;
	long rc = interrupted_read(SA_RESTART);
	check_that("sa-restart-read-goes-on", rc == 1, rc);
	rc = interrupted_read(0);
	check_that("without-it-read-is-eintr", rc == -EINTR, rc);
	handle(SIGUSR1, SA_RESTART, 0);
	pthread_create(&t, NULL, signal_main, &me);
	check_rc("nanosleep-never-restarts", nanosleep(&long_sleep, &left), -EINTR);
	check_that("nanosleep-says-what-is-left", left.tv_sec == 4, left.tv_sec);
	pthread_join(t, NULL);
	sigset_t none;
	sigemptyset(&none);
	mask(SIG_BLOCK, SIGUSR1);
	raise(SIGUSR1);
	hits = 0;
	check_rc("sigsuspend-takes-the-pending", sigsuspend(&none), -EINTR);
	check_that("sigsuspend-ran-it", hits == 1, hits);
	mask(SIG_UNBLOCK, SIGUSR1);
}

static void check_sigwait(void)
{
	struct timespec soon = {0, 50000000};
	sigset_t set;
	siginfo_t si;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR2);
	pthread_sigmask(SIG_BLOCK, &set, NULL);
	check_rc("sigtimedwait-nothing", sigtimedwait(&set, &si, &soon), -EAGAIN);
	raise(SIGUSR2);
	hits = 0;
	check_rc("sigtimedwait-takes-pending", sigtimedwait(&set, &si, &soon), SIGUSR2);
	check_that("sigwait-runs-no-handler", hits == 0 && si.si_signo == SIGUSR2, hits);
	pthread_sigmask(SIG_UNBLOCK, &set, NULL);
}

static atomic_int idle_ready, idle_stop;

static void *idle(void *arg)
{
	(void)arg;
	mask(SIG_UNBLOCK, SIGUSR1);
	idle_ready = 1;
	while (idle_stop == 0) {
		usleep(1000);
	}
	return NULL;
}

/* A signal to the process goes to a thread that does not block it. */
static void check_process_directed(void)
{
	pthread_t t;
	handle(SIGUSR1, 0, 0);
	mask(SIG_BLOCK, SIGUSR1);
	pthread_create(&t, NULL, idle, NULL);
	while (idle_ready == 0) {
		sched_yield();
	}
	kill(getpid(), SIGUSR1);
	for (int i = 0; i < 1000 && hits == 0; i++) {
		usleep(1000);
	}
	check_that("process-signal-finds-a-thread", hits == 1 && pthread_equal(handled_by, t), hits);
	check_rc("setuid-broadcast-with-threads", setuid(getuid()), 0);
	idle_stop = 1;
	pthread_join(t, NULL);
	mask(SIG_UNBLOCK, SIGUSR1);
}

static atomic_int cleaned;

static void clean(void *arg)
{
	(void)arg;
	cleaned++;
}

static void *cancelled(void *arg)
{
	char c;
	pthread_cleanup_push(clean, NULL);
	read(*(int *)arg, &c, 1);
	pthread_cleanup_pop(0);
	return NULL;
}

/* musl cancels a blocked call with a signal of its own whose handler edits
 * the interrupted pc: both halves of the frame must work. */
static void check_cancellation(void)
{
	int ends[2];
	void *result = NULL;
	pipe(ends);
	for (int i = 0; i < 20; i++) {
		pthread_t t;
		pthread_create(&t, NULL, cancelled, &ends[0]);
		usleep(i % 2 == 0 ? 5000 : 0);
		pthread_cancel(t);
		pthread_join(t, &result);
	}
	check_that("cancel-blocked-threads", result == PTHREAD_CANCELED && cleaned >= 10, cleaned);
	close(ends[0]);
	close(ends[1]);
}

/* The registers a handler uses are not the program's: integer and floating
 * point state come back as they were, whatever the handler computed. */
static void fp_noise(int signo)
{
	volatile double x = signo;
	for (int i = 0; i < 100; i++) {
		x = x * 1.5 + i;
	}
	hits++;
}

static void check_registers(void)
{
	double sum = 0, want = 0;
	signal(SIGUSR1, fp_noise);
	hits = 0;
	for (int i = 0; i < 2000; i++) {
		double a = i * 0.5, b = i * 0.25;
		raise(SIGUSR1);
		sum += a - b;
		want += i * 0.25;
	}
	check_that("registers-survive-handlers", sum == want && hits == 2000, hits);
}

static volatile sig_atomic_t counted;

static void count(int signo)
{
	(void)signo;
	counted++;
}

/* A real-time signal is delivered as often as it was sent; an ordinary one
 * at least once. */
static void check_queueing(void)
{
	sigset_t set;
	signal(SIGRTMIN + 3, count);
	sigemptyset(&set);
	sigaddset(&set, SIGRTMIN + 3);
	sigprocmask(SIG_BLOCK, &set, NULL);
	for (int i = 0; i < 50; i++) {
		raise(SIGRTMIN + 3);
		kill(getpid(), SIGRTMIN + 3);
	}
	sigprocmask(SIG_UNBLOCK, &set, NULL);
	check_rc("realtime-signals-queue", counted, 100);
}

static int altstack_flags = -1;

static void on_altstack(int signo)
{
	stack_t now;
	(void)signo;
	altstack_flags = sigaltstack(NULL, &now) == 0 ? now.ss_flags : -2;
}

static void check_altstack_state(void)
{
	static char room[65536];
	stack_t ss = {.ss_sp = room, .ss_size = sizeof room}, was;
	struct sigaction sa = {.sa_handler = on_altstack, .sa_flags = SA_ONSTACK};
	sigaltstack(&(stack_t){.ss_flags = SS_DISABLE}, NULL);
	sigaltstack(&ss, &was);
	check_rc("altstack-none", was.ss_flags, SS_DISABLE);
	sigaction(SIGUSR2, &sa, NULL);
	raise(SIGUSR2);
	check_rc("altstack-says-it-is-in-use", altstack_flags, SS_ONSTACK);
	sigaltstack(&(stack_t){.ss_flags = SS_DISABLE}, &was);
	check_rc("altstack-idle", was.ss_flags, 0);
	ss.ss_flags = 64;
	check_rc("altstack-bad-flag", sigaltstack(&ss, NULL), -EINVAL);
}

static volatile sig_atomic_t chld_count, chld_reaped;
static siginfo_t chld_info;

/* The classic handler: reaps whatever has ended, without waiting. A child
 * announced before it can be reaped would be lost here. */
static void on_chld(int signo, siginfo_t *info, void *uc)
{
	int saved = errno;
	(void)signo;
	(void)uc;
	chld_info = *info;
	chld_count++;
	while (waitpid(-1, NULL, WNOHANG) > 0) {
		chld_reaped++;
	}
	errno = saved;
}

static pid_t child_that_ends(int code, int signo)
{
	pid_t pid = fork();
	if (pid == 0) {
		if (signo != 0) {
			raise(signo);
		}
		_exit(code);
	}
	return pid;
}

static void wait_for_reaped(int want)
{
	for (int i = 0; i < 2000 && chld_reaped < want; i++) {
		usleep(1000);
	}
}

static void check_sigchld(void)
{
	struct sigaction sa = {.sa_sigaction = on_chld, .sa_flags = SA_SIGINFO | SA_RESTART}, old;
	sigaction(SIGCHLD, &sa, &old);
	pid_t pid = child_that_ends(7, 0);
	wait_for_reaped(1);
	check_that("sigchld-reaps-in-the-handler", chld_reaped == 1, chld_reaped);
	check_that("sigchld-info", chld_info.si_code == CLD_EXITED && chld_info.si_status == 7 && chld_info.si_pid == pid, chld_info.si_status);
	child_that_ends(0, SIGKILL);
	wait_for_reaped(2);
	check_that("sigchld-killed", chld_info.si_code == CLD_KILLED && chld_info.si_status == SIGKILL, chld_info.si_status);
	chld_reaped = 0;
	for (int i = 0; i < 30; i++) {
		child_that_ends(0, 0);
	}
	wait_for_reaped(30);
	check_rc("sigchld-loses-no-child", chld_reaped, 30);
	signal(SIGCHLD, SIG_IGN);
	pid = child_that_ends(0, 0);
	check_rc("ignored-children-leave-nothing", waitpid(pid, NULL, 0), -ECHILD);
	sa = (struct sigaction){.sa_handler = SIG_DFL, .sa_flags = SA_NOCLDWAIT};
	sigaction(SIGCHLD, &sa, NULL);
	pid = child_that_ends(0, 0);
	check_rc("nocldwait-leaves-nothing", waitpid(pid, NULL, 0), -ECHILD);
	signal(SIGCHLD, SIG_DFL);
	pid = child_that_ends(3, 0);
	int status = 0;
	check_rc("default-keeps-the-zombie", waitpid(pid, &status, 0) == pid ? WEXITSTATUS(status) : -1, 3);
	sigaction(SIGCHLD, &old, NULL);
}

int main(void)
{
	check_start();
	check_info_and_masks();
	check_nesting();
	check_dispositions();
	check_alternate_stack();
	check_faults();
	check_interrupted_calls();
	check_sigwait();
	check_process_directed();
	check_cancellation();
	check_registers();
	check_sigchld();
	check_queueing();
	check_altstack_state();
	return check_result("signal");
}
