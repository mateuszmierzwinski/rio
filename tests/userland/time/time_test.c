// SPDX-License-Identifier: MIT
//
// B2.5: clocks, sleeping, randomness and poll: which clocks exist and how
// they relate, that a sleep lasts what it should and says what was left when
// a signal ended it, and what poll and select report for a pipe.
#define _GNU_SOURCE
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define MS 1000000LL
#define SEC 1000000000LL

static volatile sig_atomic_t alarms;

static void on_alarm(int signo)
{
	(void)signo;
	alarms++;
}

static long long now(clockid_t clock)
{
	struct timespec ts = {0};
	clock_gettime(clock, &ts);
	return ts.tv_sec * SEC + ts.tv_nsec;
}

/* ring_in has SIGALRM arrive after us microseconds, by a child. */
static pid_t ring_in(int us)
{
	pid_t parent = getpid(), child = fork();
	if (child == 0) {
		usleep(us);
		kill(parent, SIGALRM);
		_exit(0);
	}
	return child;
}

static void spin(long long ns)
{
	long long end = now(CLOCK_MONOTONIC) + ns;
	while (now(CLOCK_MONOTONIC) < end) {
	}
}

static void check_clocks(void)
{
	static const struct {
		const char *name;
		clockid_t id;
	} clocks[] = {
		{"clock-realtime", CLOCK_REALTIME},
		{"clock-monotonic", CLOCK_MONOTONIC},
		{"clock-process-cpu", CLOCK_PROCESS_CPUTIME_ID},
		{"clock-thread-cpu", CLOCK_THREAD_CPUTIME_ID},
		{"clock-monotonic-raw", CLOCK_MONOTONIC_RAW},
		{"clock-realtime-coarse", CLOCK_REALTIME_COARSE},
		{"clock-monotonic-coarse", CLOCK_MONOTONIC_COARSE},
		{"clock-boottime", CLOCK_BOOTTIME},
	};
	struct timespec ts;
	for (size_t i = 0; i < sizeof clocks / sizeof clocks[0]; i++) {
		int bad = syscall(SYS_clock_gettime, clocks[i].id, &ts) != 0 || ts.tv_nsec < 0 || ts.tv_nsec >= SEC;
		bad = bad || syscall(SYS_clock_getres, clocks[i].id, &ts) != 0 || ts.tv_sec != 0 || ts.tv_nsec <= 0;
		check_that(clocks[i].name, !bad, bad ? -errno : ts.tv_nsec);
	}
	check_rc("clock-unknown", syscall(SYS_clock_gettime, 99, &ts), -EINVAL);
	check_rc("getres-unknown", syscall(SYS_clock_getres, 99, &ts), -EINVAL);
	check_rc("getres-null", syscall(SYS_clock_getres, CLOCK_MONOTONIC, NULL), 0);
	check_rc("clock-bad-pointer", syscall(SYS_clock_gettime, CLOCK_MONOTONIC, 8), -EFAULT);
	check_rc("settime-monotonic", syscall(SYS_clock_settime, CLOCK_MONOTONIC, &ts), -EINVAL);
}

static void check_clock_relations(void)
{
	long long last = 0, back = 0, cpu, wall;
	for (int i = 0; i < 20000; i++) {
		long long t = now(CLOCK_MONOTONIC);
		back += t < last;
		last = t;
	}
	check_that("monotonic-never-back", back == 0, back);
	wall = now(CLOCK_MONOTONIC);
	cpu = now(CLOCK_PROCESS_CPUTIME_ID);
	usleep(100000);
	wall = now(CLOCK_MONOTONIC) - wall;
	cpu = now(CLOCK_PROCESS_CPUTIME_ID) - cpu;
	check_that("sleep-uses-no-cpu", cpu < wall / 2, cpu / MS);
	cpu = now(CLOCK_THREAD_CPUTIME_ID);
	spin(80 * MS);
	cpu = now(CLOCK_THREAD_CPUTIME_ID) - cpu;
	check_that("spinning-uses-cpu", cpu > 20 * MS && cpu < 400 * MS, cpu / MS);
	struct timeval tv = {0};
	gettimeofday(&tv, NULL);
	long long apart = llabs(now(CLOCK_REALTIME) / MS - (tv.tv_sec * 1000LL + tv.tv_usec / 1000));
	check_that("gettimeofday-is-realtime", apart < 500, apart);
	struct tms t;
	clock_t a = times(&t);
	usleep(100000);
	long ticks = times(&t) - a;
	check_that("times-counts-hundredths", ticks >= 9 && ticks < 100, ticks);
	check_that("clock-counts-cpu", clock() > 20000, clock());
}

static void check_sleep(void)
{
	struct timespec req = {0, 50 * MS}, rem = {9, 9}, bad = {0, SEC}, neg = {-1, 0};
	long long t = now(CLOCK_MONOTONIC);
	check_rc("nanosleep", nanosleep(&req, NULL), 0);
	t = now(CLOCK_MONOTONIC) - t;
	check_that("nanosleep-lasts", t >= 50 * MS && t < 500 * MS, t / MS);
	check_rc("nanosleep-bad-nsec", nanosleep(&bad, NULL), -EINVAL);
	check_rc("nanosleep-negative", nanosleep(&neg, NULL), -EINVAL);
	t = now(CLOCK_MONOTONIC) + 60 * MS;
	struct timespec at = {t / SEC, t % SEC};
	check_rc("absolute-sleep", -clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL), 0);
	t = now(CLOCK_MONOTONIC) - t;
	check_that("absolute-sleep-ends-on-time", t >= 0 && t < 400 * MS, t / MS);
	check_rc("absolute-in-the-past", -clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL), 0);
	t = now(CLOCK_REALTIME) + 40 * MS;
	at = (struct timespec){t / SEC, t % SEC};
	check_rc("absolute-realtime", -clock_nanosleep(CLOCK_REALTIME, TIMER_ABSTIME, &at, NULL), 0);
	t = now(CLOCK_REALTIME) - t;
	check_that("absolute-realtime-on-time", t >= 0 && t < 400 * MS, t / MS);
	check_rc("sleep-unknown-clock", syscall(SYS_clock_nanosleep, 99, 0, &req, NULL), -EINVAL);
	req = (struct timespec){3, 0};
	pid_t child = ring_in(100000);
	check_rc("sleep-interrupted", nanosleep(&req, &rem), -EINTR);
	t = rem.tv_sec * SEC + rem.tv_nsec;
	check_that("sleep-says-what-was-left", t > SEC && t < 3 * SEC, t / MS);
	waitpid(child, NULL, 0);
}

static void check_random(void)
{
	unsigned char a[4096], b[4096];
	int seen[256] = {0}, kinds = 0;
	check_rc("getrandom", getrandom(a, sizeof a, 0), sizeof a);
	check_rc("getrandom-nonblock", getrandom(b, sizeof b, GRND_NONBLOCK), sizeof b);
	check_that("getrandom-differs", memcmp(a, b, sizeof a) != 0, 0);
	for (size_t i = 0; i < sizeof a; i++) {
		kinds += seen[a[i]]++ == 0;
	}
	check_that("getrandom-is-spread", kinds > 240, kinds);
	check_rc("getrandom-nothing", getrandom(a, 0, 0), 0);
	check_rc("getrandom-unknown-flag", syscall(SYS_getrandom, a, 16, 0x100), -EINVAL);
	check_rc("getrandom-bad-pointer", syscall(SYS_getrandom, 8, 16, 0), -EFAULT);
}

static void check_poll(void)
{
	int p[2], q[2];
	pipe(p);
	pipe(q);
	struct pollfd f[3] = {{p[0], POLLIN, 0}, {p[1], POLLOUT, 0}, {-1, POLLIN, 77}};
	check_rc("poll-writable-only", poll(f, 3, 0), 1);
	check_that("poll-revents", f[0].revents == 0 && f[1].revents == POLLOUT && f[2].revents == 0, f[1].revents);
	long long t = now(CLOCK_MONOTONIC);
	check_rc("poll-times-out", poll(f, 1, 60), 0);
	t = now(CLOCK_MONOTONIC) - t;
	check_that("poll-timeout-lasts", t >= 59 * MS && t < 500 * MS, t / MS);
	write(p[1], "x", 1);
	check_rc("poll-readable", poll(f, 1, -1), 1);
	check_that("poll-pollin", f[0].revents == POLLIN, f[0].revents);
	close(q[1]);
	f[0] = (struct pollfd){q[0], POLLIN, 0};
	check_rc("poll-hangup", poll(f, 1, -1), 1);
	check_that("poll-pollhup", (f[0].revents & POLLHUP) != 0, f[0].revents);
	close(q[0]);
	f[0] = (struct pollfd){q[0], POLLIN, 0};
	check_rc("poll-closed", poll(f, 1, -1), 1);
	check_that("poll-pollnval", f[0].revents == POLLNVAL, f[0].revents);
	t = now(CLOCK_MONOTONIC);
	check_rc("poll-nothing-sleeps", poll(NULL, 0, 30), 0);
	check_that("poll-nothing-lasts", now(CLOCK_MONOTONIC) - t >= 29 * MS, 0);
	char c;
	read(p[0], &c, 1);
	f[0] = (struct pollfd){p[0], POLLIN, 0};
	pid_t child = ring_in(80000);
	check_rc("poll-interrupted", poll(f, 1, 5000), -EINTR);
	waitpid(child, NULL, 0);
	child = fork();
	if (child == 0) {
		usleep(50000);
		write(p[1], "y", 1);
		_exit(0);
	}
	t = now(CLOCK_MONOTONIC);
	check_rc("poll-woken-by-a-write", poll(f, 1, 5000), 1);
	t = now(CLOCK_MONOTONIC) - t;
	check_that("poll-woken-at-once", t < 1000 * MS, t / MS);
	waitpid(child, NULL, 0);
	close(p[0]);
	close(p[1]);
}

/* A blocked signal let in by ppoll's mask ends it; the mask is the old one
 * afterwards. */
static void check_masks(void)
{
	sigset_t set, none, is;
	struct timespec ts = {2, 0}, zero = {0, 0};
	int before = alarms;
	sigemptyset(&none);
	sigemptyset(&set);
	sigaddset(&set, SIGALRM);
	sigprocmask(SIG_BLOCK, &set, NULL);
	raise(SIGALRM);
	check_rc("ppoll-lets-the-signal-in", ppoll(NULL, 0, &ts, &none), -EINTR);
	check_that("ppoll-ran-the-handler", alarms == before + 1, alarms);
	sigprocmask(SIG_BLOCK, NULL, &is);
	check_that("ppoll-mask-is-back", sigismember(&is, SIGALRM) == 1, 0);
	raise(SIGALRM);
	check_rc("pselect-lets-the-signal-in", pselect(0, NULL, NULL, NULL, &ts, &none), -EINTR);
	check_rc("ppoll-without-a-mask", ppoll(NULL, 0, &zero, NULL), 0);
	sigprocmask(SIG_UNBLOCK, &set, NULL);
}

static void check_select(void)
{
	int p[2];
	fd_set r, w;
	struct timeval tv = {0, 50000};
	pipe(p);
	FD_ZERO(&r);
	FD_ZERO(&w);
	FD_SET(p[0], &r);
	FD_SET(p[1], &w);
	check_rc("select-writable", select(p[1] + 1, &r, &w, NULL, &tv), 1);
	check_that("select-sets", !FD_ISSET(p[0], &r) && FD_ISSET(p[1], &w), 0);
	FD_SET(p[0], &r);
	tv = (struct timeval){0, 50000};
	check_rc("select-times-out", select(p[0] + 1, &r, NULL, NULL, &tv), 0);
	check_that("select-clears", !FD_ISSET(p[0], &r), 0);
	write(p[1], "x", 1);
	FD_SET(p[0], &r);
	check_rc("select-readable", select(p[0] + 1, &r, NULL, NULL, NULL), 1);
	close(p[0]);
	FD_ZERO(&r);
	FD_SET(p[0], &r);
	check_rc("select-closed", select(p[0] + 1, &r, NULL, NULL, &tv), -EBADF);
	close(p[1]);
}

static void check_alarm(void)
{
	struct itimerval it = {{0, 0}, {0, 60000}}, left;
	int before = alarms;
	check_rc("setitimer", setitimer(ITIMER_REAL, &it, NULL), 0);
	getitimer(ITIMER_REAL, &left);
	check_that("getitimer", left.it_value.tv_usec > 0 && left.it_value.tv_usec <= 60000, left.it_value.tv_usec);
	struct timespec ts = {1, 0};
	check_rc("itimer-interrupts-a-sleep", nanosleep(&ts, NULL), -EINTR);
	check_that("itimer-rang-once", alarms == before + 1, alarms - before);
	alarm(10);
	check_rc("alarm-says-what-was-left", alarm(0), 10);
}

static long long used_ns(const struct rusage *u)
{
	return (u->ru_utime.tv_sec + u->ru_stime.tv_sec) * SEC + (u->ru_utime.tv_usec + u->ru_stime.tv_usec) * 1000LL;
}

static void *spinner(void *arg)
{
	(void)arg;
	spin(150 * MS);
	return NULL;
}

static void check_usage(void)
{
	struct rusage u = {0}, kids = {0}, child = {0};
	int status;
	spin(30 * MS);
	check_rc("getrusage", getrusage(RUSAGE_SELF, &u), 0);
	check_that("getrusage-counts", used_ns(&u) > 20 * MS, used_ns(&u) / MS);
	check_rc("getrusage-unknown", syscall(SYS_getrusage, 7, &u), -EINVAL);
	getrusage(RUSAGE_CHILDREN, &kids);
	pid_t pid = fork();
	if (pid == 0) {
		spin(80 * MS);
		_exit(0);
	}
	check_rc("wait4-usage", wait4(pid, &status, 0, &child) == pid ? 0 : -1, 0);
	check_that("wait4-counts-the-child", used_ns(&child) > 20 * MS && used_ns(&child) < 400 * MS, used_ns(&child) / MS);
	getrusage(RUSAGE_CHILDREN, &u);
	check_that("children-grow-by-it", used_ns(&u) - used_ns(&kids) > 20 * MS, (used_ns(&u) - used_ns(&kids)) / MS);
}

static void check_thread_clock(void)
{
	pthread_t t;
	clockid_t clock = 0;
	pthread_create(&t, NULL, spinner, NULL);
	check_rc("pthread-getcpuclockid", -pthread_getcpuclockid(t, &clock), 0);
	usleep(70000);
	long long n = now(clock);
	check_that("another-threads-clock", n > 5 * MS && n < 400 * MS, n / MS);
	pthread_join(t, NULL);
	struct timespec ts;
	check_rc("clock-getcpuclockid", -clock_getcpuclockid(getppid(), &clock), 0);
	check_rc("no-such-process-clock", syscall(SYS_clock_gettime, -(999999 * 8) - 6, &ts), -EINVAL);
}

static void check_repeating(void)
{
	struct itimerval it = {{0, 20000}, {0, 20000}}, off = {{0, 0}, {0, 0}}, was;
	int before = alarms;
	long long end = now(CLOCK_MONOTONIC) + 210 * MS;
	setitimer(ITIMER_REAL, &it, NULL);
	while (now(CLOCK_MONOTONIC) < end) {
		usleep(5000);
	}
	setitimer(ITIMER_REAL, &off, &was);
	int rang = alarms - before;
	check_that("repeating-timer", rang >= 6 && rang <= 11, rang);
	check_that("setitimer-says-the-old", was.it_interval.tv_usec == 20000, was.it_interval.tv_usec);
	usleep(50000);
	check_that("timer-off-is-off", alarms - before == rang, alarms - before);
	it.it_value.tv_usec = 1000000;
	check_rc("setitimer-bad-usec", setitimer(ITIMER_REAL, &it, NULL), -EINVAL);
	setitimer(ITIMER_REAL, &(struct itimerval){{0, 0}, {0, 30000}}, NULL);
	pid_t pid = fork();
	if (pid == 0) {
		getitimer(ITIMER_REAL, &was);
		_exit(was.it_value.tv_usec != 0);
	}
	int status = -1;
	while (waitpid(pid, &status, 0) < 0) {
	}
	check_that("fork-has-no-timer", status == 0, status);
}

int main(void)
{
	struct sigaction sa = {.sa_handler = on_alarm, .sa_flags = SA_RESTART};
	check_start();
	sigaction(SIGALRM, &sa, NULL);
	check_clocks();
	check_clock_relations();
	check_sleep();
	check_random();
	check_poll();
	check_masks();
	check_select();
	check_alarm();
	check_usage();
	check_thread_clock();
	check_repeating();
	return check_result("time");
}
