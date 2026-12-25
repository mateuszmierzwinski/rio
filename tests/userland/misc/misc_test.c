// SPDX-License-Identifier: MIT
//
// B2.7: what a program asks about the machine and about itself: sysinfo,
// uname, limits, affinity, how a process ends, and ioctl on the kinds of
// descriptor there are.
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define MEMBARRIER_QUERY 0
#define MEMBARRIER_PRIVATE_EXPEDITED (1 << 3)
#define MEMBARRIER_REGISTER_PRIVATE_EXPEDITED (1 << 4)

static void check_machine(void)
{
	struct sysinfo si;
	struct utsname u;
	struct timespec up;
	memset(&si, 0xff, sizeof si);
	check_rc("sysinfo", sysinfo(&si), 0);
	clock_gettime(CLOCK_BOOTTIME, &up);
	check_that("sysinfo-uptime", labs((long)si.uptime - (long)up.tv_sec) <= 2, si.uptime);
	unsigned long long total = (unsigned long long)si.totalram * si.mem_unit;
	unsigned long long spare = (unsigned long long)si.freeram * si.mem_unit;
	check_that("sysinfo-ram", total > (64ull << 20) && spare > 0 && spare < total, (long)(total >> 20));
	check_that("sysinfo-procs", si.procs >= 1 && si.procs < 60000, si.procs);
	check_rc("sysinfo-bad-pointer", syscall(SYS_sysinfo, 8), -EFAULT);
	check_that("sysconf-memory-agrees", llabs((long long)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE) - (long long)total) < (1 << 20), sysconf(_SC_PHYS_PAGES));
	check_rc("uname", uname(&u), 0);
	check_that("uname-machine", strcmp(u.machine, "riscv64") == 0 && u.sysname[0] && u.release[0] && u.nodename[0], 0);
	check_rc("uname-bad-pointer", syscall(SYS_uname, 8), -EFAULT);
	char host[65];
	check_that("gethostname", gethostname(host, sizeof host) == 0 && strcmp(host, u.nodename) == 0, 0);
	struct statvfs fs;
	check_that("statvfs", statvfs("/", &fs) == 0 && fs.f_namemax == 255 && fs.f_frsize >= 512 && fs.f_blocks > 0 && fs.f_bfree <= fs.f_blocks, (long)fs.f_namemax);
	unsigned cpu = 99, node = 99;
	check_rc("getcpu", syscall(SYS_getcpu, &cpu, &node, NULL), 0);
	check_that("getcpu-numbers", cpu < 1024 && node == 0, cpu);
}

#ifdef __riscv
/* What the processor has, asked the architecture's way: the base, F, D, C
 * and the two bit-manipulation extensions every board this runs on has, and
 * "unknown" for a key there is none of. A runtime's compiler picks its
 * instructions by this. */
static void check_hwprobe(void)
{
	struct {
		long long key;
		unsigned long long value;
	} p[3] = {{3, 0}, {4, 0}, {4242, 7}};
	check_rc("hwprobe", syscall(258 /* riscv_hwprobe */, p, 3, 0, NULL, 0), 0);
	check_that("hwprobe-base", p[0].key == 3 && (p[0].value & 1) != 0, p[0].value);
	check_that("hwprobe-fd-c-zba-zbb", p[1].key == 4 && (p[1].value & 0x1b) == 0x1b, p[1].value);
	check_that("hwprobe-unknown-key", p[2].key == -1 && p[2].value == 0, p[2].key);
}
#else
static void check_hwprobe(void)
{
}
#endif

static void check_affinity(void)
{
	cpu_set_t set, one;
	CPU_ZERO(&set);
	check_rc("getaffinity", sched_getaffinity(0, sizeof set, &set), 0);
	int n = CPU_COUNT(&set);
	check_that("getaffinity-counts", n >= 1 && n == sysconf(_SC_NPROCESSORS_ONLN), n);
	long raw = syscall(SYS_sched_getaffinity, 0, sizeof set, &set);
	check_that("getaffinity-raw-size", raw >= 8 && raw % 8 == 0, raw);
	check_rc("getaffinity-odd-size", syscall(SYS_sched_getaffinity, 0, 3, &set), -EINVAL);
	int first = 0;
	while (!CPU_ISSET(first, &set)) {
		first++;
	}
	CPU_ZERO(&one);
	CPU_SET(first, &one);
	check_rc("setaffinity-one", sched_setaffinity(0, sizeof one, &one), 0);
	sched_getaffinity(0, sizeof one, &one);
	check_rc("setaffinity-took", CPU_COUNT(&one), 1);
	int there = 0;
	for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
		unsigned on = 9999;
		if (!CPU_ISSET(cpu, &set)) {
			continue;
		}
		CPU_ZERO(&one);
		CPU_SET(cpu, &one);
		there += sched_setaffinity(0, sizeof one, &one) == 0 && syscall(SYS_getcpu, &on, NULL, NULL) == 0 && on == (unsigned)cpu;
	}
	check_that("every-cpu-can-be-pinned", there == n, there);
	check_rc("setaffinity-back", sched_setaffinity(0, sizeof set, &set), 0);
	CPU_ZERO(&one);
	check_rc("setaffinity-nothing", sched_setaffinity(0, sizeof one, &one), -EINVAL);
	check_rc("affinity-of-nobody", sched_getaffinity(999999, sizeof set, &set), -ESRCH);
}

static void check_limits(void)
{
	struct rlimit r, was, back;
	check_rc("getrlimit-nofile", getrlimit(RLIMIT_NOFILE, &was), 0);
	check_that("nofile-sane", was.rlim_cur >= 64 && was.rlim_cur <= was.rlim_max, (long)was.rlim_cur);
	r = (struct rlimit){40, was.rlim_max};
	check_rc("setrlimit-lower", setrlimit(RLIMIT_NOFILE, &r), 0);
	getrlimit(RLIMIT_NOFILE, &back);
	check_rc("setrlimit-took", (long)back.rlim_cur, 40);
	int fds[64], n = 0;
	while (n < 64 && (fds[n] = dup(1)) >= 0) {
		n++;
	}
	check_that("nofile-is-enforced", n < 40 && errno == EMFILE, n);
	while (n > 0) {
		close(fds[--n]);
	}
	check_rc("setrlimit-back", setrlimit(RLIMIT_NOFILE, &was), 0);
	r = (struct rlimit){10, 5};
	check_rc("soft-over-hard", setrlimit(RLIMIT_NOFILE, &r), -EINVAL);
	static const int others[] = {RLIMIT_STACK, RLIMIT_AS, RLIMIT_DATA, RLIMIT_CORE, RLIMIT_FSIZE, RLIMIT_NPROC, RLIMIT_CPU, RLIMIT_MEMLOCK};
	int bad = 0;
	for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) {
		bad += getrlimit(others[i], &r) != 0 || r.rlim_cur > r.rlim_max;
	}
	check_rc("getrlimit-the-rest", bad, 0);
	getrlimit(RLIMIT_STACK, &r);
	check_that("stack-limit", r.rlim_cur >= (1u << 16), (long)r.rlim_cur);
	struct rlimit small = {1 << 20, r.rlim_max};
	check_rc("stack-limit-lowered", setrlimit(RLIMIT_STACK, &small) == 0 && getrlimit(RLIMIT_STACK, &back) == 0 ? (long)back.rlim_cur : -1, 1 << 20);
	setrlimit(RLIMIT_STACK, &r);
	check_rc("rlimit-unknown", syscall(SYS_prlimit64, 0, 99, NULL, &r), -EINVAL);
	check_rc("prlimit-own-pid", prlimit(getpid(), RLIMIT_NOFILE, NULL, &r), 0);
	check_rc("prlimit-nobody", prlimit(999999, RLIMIT_NOFILE, NULL, &r), -ESRCH);
}

static void *sleeps_for_ever(void *arg)
{
	(void)arg;
	for (;;) {
		pause();
	}
	return NULL;
}

/* ended is how a child that ran body ended, as wait reports it. */
static int ended(void (*body)(void))
{
	int status = -1;
	pid_t pid = fork();
	if (pid == 0) {
		body();
		_exit(99);
	}
	waitpid(pid, &status, 0);
	return status;
}

static void exits_with_threads(void)
{
	pthread_t t;
	for (int i = 0; i < 3; i++) {
		pthread_create(&t, NULL, sleeps_for_ever, NULL);
	}
	syscall(SYS_exit_group, 7);
}

static void *exits_everyone(void *arg)
{
	(void)arg;
	exit(5);
}

static void exits_from_a_thread(void)
{
	pthread_t t;
	pthread_create(&t, NULL, exits_everyone, NULL);
	sleeps_for_ever(NULL);
}

static void exits_with_a_large_code(void)
{
	_exit(0x1234);
}

static void aborts(void)
{
	abort();
}

/* A program started by a path relative to where its parent is, as make and
 * every script that says ./configure does. */
static void runs_itself_from_here(void)
{
	char path[256] = "";
	readlink("/proc/self/exe", path, sizeof path - 1);
	char *slash = strrchr(path, '/');
	if (slash == NULL) {
		_exit(98);
	}
	char here[258];
	snprintf(here, sizeof here, "./%s", slash + 1);
	*slash = '\0';
	chdir(path[0] != '\0' ? path : "/");
	execl(here, here, "relative", (char *)NULL);
	_exit(errno);
}

static void check_endings(void)
{
	int status = ended(exits_with_threads);
	check_that("exit-group-ends-every-thread", WIFEXITED(status) && WEXITSTATUS(status) == 7, status);
	status = ended(exits_from_a_thread);
	check_that("exit-from-a-thread", WIFEXITED(status) && WEXITSTATUS(status) == 5, status);
	status = ended(exits_with_a_large_code);
	check_that("exit-code-is-a-byte", WIFEXITED(status) && WEXITSTATUS(status) == 0x34, status);
	status = ended(aborts);
	check_that("abort", WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, status);
	check_rc("wait-nobody", waitpid(-1, NULL, 0), -ECHILD);
	pid_t pid = fork();
	if (pid == 0) {
		usleep(100000);
		_exit(0);
	}
	check_rc("wait-nohang", waitpid(pid, NULL, WNOHANG), 0);
	check_rc("wait-then", waitpid(pid, NULL, 0) == pid, 1);
	status = ended(runs_itself_from_here);
#ifdef __riscv
	struct utsname u;
	uname(&u);
	if (strcmp(u.sysname, "Linux") != 0) /* qemu-user cannot exec for a test */
#endif
		check_rc("exec-by-a-relative-path", WIFEXITED(status) ? WEXITSTATUS(status) : -status, 43);
	siginfo_t si = {0};
	pid = fork();
	if (pid == 0) {
		_exit(3);
	}
	check_rc("waitid", waitid(P_PID, pid, &si, WEXITED | WNOWAIT), 0);
	check_that("waitid-info", si.si_signo == SIGCHLD && si.si_code == CLD_EXITED && si.si_status == 3 && si.si_pid == pid, si.si_status);
	check_rc("waitid-nowait-left-it", waitpid(pid, NULL, 0) == pid, 1);
}

static void check_ioctl(void)
{
	int p[2], n = -1, fd = open("/dev/null", O_RDWR), val = 1;
	struct winsize ws;
	struct termios t;
	pipe(p);
	write(p[1], "abc", 3);
	check_rc("fionread-pipe", ioctl(p[0], FIONREAD, &n) == 0 ? n : -1, 3);
	check_rc("fionbio", ioctl(p[0], FIONBIO, &val) == 0 ? (fcntl(p[0], F_GETFL) & O_NONBLOCK) != 0 : -1, 1);
	check_rc("fioclex", ioctl(p[0], FIOCLEX) == 0 ? fcntl(p[0], F_GETFD) : -1, FD_CLOEXEC);
	check_rc("winsize-of-a-pipe", ioctl(p[0], TIOCGWINSZ, &ws), -ENOTTY);
	check_rc("isatty-pipe", isatty(p[0]), 0);
	check_rc("tcgetattr-of-null", tcgetattr(fd, &t), -ENOTTY);
	check_rc("ioctl-unknown", ioctl(fd, 0x12345678, &n), -ENOTTY);
	check_rc("ioctl-closed", ioctl(998, FIONREAD, &n), -EBADF);
	close(p[0]);
	close(p[1]);
	close(fd);
	int m = posix_openpt(O_RDWR | O_NOCTTY);
	check_that("openpt", m >= 0 && grantpt(m) == 0 && unlockpt(m) == 0, m);
	char name[64] = "";
	ptsname_r(m, name, sizeof name);
	int s = open(name, O_RDWR | O_NOCTTY);
	check_rc("isatty-pty", isatty(s), 1);
	struct winsize want = {33, 99, 0, 0};
	check_rc("winsize-set", ioctl(m, TIOCSWINSZ, &want), 0);
	check_that("winsize-seen", ioctl(s, TIOCGWINSZ, &ws) == 0 && ws.ws_row == 33 && ws.ws_col == 99, ws.ws_col);
	check_rc("tcgetattr-pty", tcgetattr(s, &t), 0);
	check_that("pty-starts-canonical", (t.c_lflag & (ICANON | ECHO)) == (ICANON | ECHO), t.c_lflag);
	t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
	tcsetattr(s, TCSANOW, &t);
	char c = 0;
	write(m, "q", 1);
	check_that("pty-raw-read", read(s, &c, 1) == 1 && c == 'q', c);
	close(s);
	close(m);
}

#ifndef SCHED_RESET_ON_FORK
#define SCHED_RESET_ON_FORK 0x40000000
#endif

static int child_policy(void)
{
	int status = -1;
	pid_t child = fork();
	if (child == 0)
		_exit((int)syscall(SYS_sched_getscheduler, 0) & 0xff);
	waitpid(child, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* A real-time thread's child is real-time too, unless the thread asked for
 * its class not to be handed on (a display server that starts programs).
 * Root only: nobody else is given the class. */
static void check_what_a_child_is_given(void)
{
	struct sched_param rt = {.sched_priority = 3}, none = {0};
	if (geteuid() != 0)
		return;
	check_rc("round-robin", syscall(SYS_sched_setscheduler, 0, SCHED_RR, &rt), 0);
	check_rc("a-child-is-given-it", child_policy(), SCHED_RR);
	check_rc("round-robin-not-handed-on", syscall(SYS_sched_setscheduler, 0, SCHED_RR | SCHED_RESET_ON_FORK, &rt), 0);
	check_rc("getscheduler-says-so", syscall(SYS_sched_getscheduler, 0), SCHED_RR | SCHED_RESET_ON_FORK);
	check_rc("a-child-is-not-given-it", child_policy(), SCHED_OTHER);
	check_rc("fair-again", syscall(SYS_sched_setscheduler, 0, SCHED_BATCH, &none), 0);
}

static void check_scheduling(void)
{
	struct sched_param p = {0}, rt = {.sched_priority = 10};
	errno = 0;
	check_that("getpriority", getpriority(PRIO_PROCESS, 0) == 0 && errno == 0, getpriority(PRIO_PROCESS, 0));
	check_rc("raw-getpriority-is-biased", syscall(SYS_getpriority, PRIO_PROCESS, 0), 20);
	check_rc("batch-by-thread-id", syscall(SYS_sched_setscheduler, gettid(), SCHED_BATCH, &p), 0);
	check_rc("getscheduler", syscall(SYS_sched_getscheduler, 0), SCHED_BATCH);
	check_rc("nice-by-thread-id", setpriority(PRIO_PROCESS, gettid(), 19), 0);
	check_rc("nice-took", getpriority(PRIO_PROCESS, 0), 19);
	check_rc("nice-nobody", setpriority(PRIO_PROCESS, 999999, 1), -ESRCH);
	check_rc("fair-with-a-priority", syscall(SYS_sched_setscheduler, 0, SCHED_OTHER, &rt), -EINVAL);
	check_rc("fifo-without-a-priority", syscall(SYS_sched_setscheduler, 0, SCHED_FIFO, &p), -EINVAL);
	check_rc("policy-unknown", syscall(SYS_sched_setscheduler, 0, 77, &p), -EINVAL);
	check_rc("priority-range", sched_get_priority_max(SCHED_FIFO) * 100 + sched_get_priority_min(SCHED_RR), 9901);
	check_what_a_child_is_given();
	int status = 0;
	pid_t child = fork();
	if (child == 0) {
		setrlimit(RLIMIT_RTPRIO, &(struct rlimit){0, 0}); /* some systems grant it */
		int wrong = geteuid() == 0 && (setgid(1000) != 0 || setuid(1000) != 0);
		wrong += setpriority(PRIO_PROCESS, 0, -5) == 0 || errno != EACCES;
		wrong += syscall(SYS_sched_setscheduler, 0, SCHED_FIFO, &rt) == 0 || errno != EPERM;
		_exit(wrong);
	}
	waitpid(child, &status, 0);
	check_rc("a-user-cannot-ask-for-more", status, 0);
}

static void check_self(void)
{
	char name[16] = "";
	check_rc("prctl-set-name", prctl(PR_SET_NAME, "a-name-that-is-long"), 0);
	check_that("prctl-get-name", prctl(PR_GET_NAME, name) == 0 && strcmp(name, "a-name-that-is-") == 0, 0);
	check_rc("prctl-unknown", prctl(9999, 0, 0, 0, 0), -EINVAL);
	check_that("getppid", getppid() != getpid(), getppid()); /* 0 for init */
	check_that("gettid-is-the-pid", gettid() == getpid(), gettid());
	check_rc("getpgid", getpgid(0) == getpgrp(), 1);
	check_rc("getsid", getsid(0) > 0 || getsid(0) == 0, 1);
	check_rc("getpgid-nobody", getpgid(999999), -ESRCH);
	gid_t groups[64];
	check_that("getgroups", getgroups(64, groups) >= 0 && getgroups(0, NULL) >= 0, getgroups(0, NULL));
	uid_t r, e, s;
	check_that("getresuid", getresuid(&r, &e, &s) == 0 && r == getuid() && e == geteuid(), (long)s);
	long caps = syscall(SYS_membarrier, MEMBARRIER_QUERY, 0, 0);
	check_that("membarrier-query", caps > 0 && (caps & MEMBARRIER_PRIVATE_EXPEDITED), caps);
	check_rc("membarrier-unregistered", syscall(SYS_membarrier, MEMBARRIER_PRIVATE_EXPEDITED, 0, 0), -EPERM);
	check_rc("membarrier-register", syscall(SYS_membarrier, MEMBARRIER_REGISTER_PRIVATE_EXPEDITED, 0, 0), 0);
	check_rc("membarrier", syscall(SYS_membarrier, MEMBARRIER_PRIVATE_EXPEDITED, 0, 0), 0);
	check_rc("membarrier-unknown", syscall(SYS_membarrier, 1 << 30, 0, 0), -EINVAL);
	check_rc("personality-query", syscall(SYS_personality, 0xffffffff) >= 0, 1);
	check_rc("sched-yield", sched_yield(), 0);
	check_rc("no-such-call", syscall(500), -ENOSYS);
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		return strcmp(argv[1], "relative") == 0 ? 43 : 1;
	}
	check_start();
	check_machine();
	check_hwprobe();
	check_affinity();
	check_limits();
	check_endings();
	check_ioctl();
	check_self();
	check_scheduling();
	return check_result("misc");
}
