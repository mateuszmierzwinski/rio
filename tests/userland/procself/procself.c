// SPDX-License-Identifier: MIT
//
// B4.1: the /proc files musl and Mesa read, checked the way they use them.
// Prints one "name=... ok|FAIL detail" line per check and exits 0 only when
// every check passed. Runs the same on Linux (the reference) and minikern.
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

/* exe: an absolute link whose target is this program's ELF file. */
static void check_exe(void)
{
	char target[256] = {0};
	ssize_t n = readlink("/proc/self/exe", target, sizeof target - 1);
	check_text("exe-readlink", n > 0 && target[0] == '/', n > 0 ? target : "(none)");
	struct stat l, s;
	check_text("exe-lstat-is-link", lstat("/proc/self/exe", &l) == 0 && S_ISLNK(l.st_mode), "");
	check_text("exe-stat-is-file", stat("/proc/self/exe", &s) == 0 && S_ISREG(s.st_mode), "");
	char magic[4] = {0};
	int fd = open("/proc/self/exe", O_RDONLY);
	int got = fd >= 0 ? (int)read(fd, magic, 4) : -1;
	check_text("exe-open-is-elf", got == 4 && memcmp(magic, "\177ELF", 4) == 0, "");
	if (fd >= 0) {
		close(fd);
	}
}

/* fd_target is what /proc/self/fd/<fd> points at, "" when it is no link. */
static const char *fd_target(int fd)
{
	static char target[256];
	char link[64];
	snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
	ssize_t n = readlink(link, target, sizeof target - 1);
	target[n > 0 ? n : 0] = '\0';
	return target;
}

/* fd: each descriptor a link to what it is, and no others. realpath() and
 * ttyname() of a libc read these. */
static void check_fd(void)
{
	struct stat l, s;
	int ends[2], seen = 0, fd = open("/proc/self/../self/exe", O_RDONLY);
	char self[256] = {0}, same[256];
	check_text("fd-of-file", readlink("/proc/self/exe", self, sizeof self - 1) > 0 &&
	       strcmp(fd_target(fd), self) == 0, fd_target(fd));
	char link[64];
	snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
	check_text("fd-lstat-is-link", lstat(link, &l) == 0 && S_ISLNK(l.st_mode), "");
	check_text("fd-stat-is-file", stat(link, &s) == 0 && S_ISREG(s.st_mode), "");
	check_text("pipe", pipe(ends) == 0, "");
	snprintf(same, sizeof same, "%s", fd_target(ends[0]));
	check_text("fd-pipe-both-ends", strncmp(same, "pipe:[", 6) == 0 && strcmp(same, fd_target(ends[1])) == 0, same);
	DIR *d = opendir("/proc/self/fd");
	for (struct dirent *e = d != NULL ? readdir(d) : NULL; e != NULL; e = readdir(d)) {
		seen += e->d_name[0] != '.' && (atoi(e->d_name) == fd || atoi(e->d_name) == ends[0] ||
						atoi(e->d_name) == ends[1]);
	}
	check_text("fd-directory-lists-them", seen == 3, "");
	if (d != NULL) {
		closedir(d);
	}
	close(ends[0]);
	check_text("fd-closed-is-gone", fd_target(ends[0])[0] == '\0' && fd_target(200)[0] == '\0', "");
	check_text("fd-odd-names-refused", access("/proc/self/fd/03", F_OK) != 0 && access("/proc/self/fd/x", F_OK) != 0 &&
	       access("/proc/self/fd/99999999999", F_OK) != 0, "");
	close(ends[1]);
	close(fd);
}

/* first_line reads the first line of path into buf; 0 when it cannot. */
static int first_line(const char *path, char *buf, size_t cap)
{
	FILE *f = fopen(path, "r");
	if (f == NULL) {
		return 0;
	}
	int ok = fgets(buf, (int)cap, f) != NULL;
	fclose(f);
	buf[strcspn(buf, "\n")] = '\0';
	return ok;
}

/* line_with leaves in buf the first line of path that holds word. */
static int line_with(const char *path, const char *word, char *buf, size_t cap)
{
	FILE *f = fopen(path, "r");
	int found = 0;
	while (f != NULL && !found && fgets(buf, (int)cap, f) != NULL) {
		found = strstr(buf, word) != NULL;
	}
	if (f != NULL) {
		fclose(f);
	}
	buf[strcspn(buf, "\n")] = '\0';
	return found;
}

/* names_seen counts the lines of /proc/kobjects that end in name. */
static int names_seen(const char *name)
{
	char line[256];
	int n = 0;
	FILE *f = fopen("/proc/kobjects", "r");
	while (f != NULL && fgets(line, sizeof line, f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		const char *last = strrchr(line, ' ');
		n += last != NULL && strcmp(last + 1, name) == 0;
	}
	if (f != NULL) {
		fclose(f);
	}
	return n;
}

static void *named(void *arg)
{
	char inherited[16] = "";
	prctl(PR_GET_NAME, inherited);
	*(int *)arg = strcmp(inherited, "parent-name") == 0;
	prctl(PR_SET_NAME, "worker:disk$0");
	*(int *)arg += names_seen("worker:disk$0") == 1;
	return NULL;
}

static pthread_barrier_t met;

static void *waits(void *arg)
{
	*(pid_t *)arg = gettid();
	pthread_barrier_wait(&met);
	pthread_barrier_wait(&met);
	return NULL;
}

static int entries(const char *path)
{
	int n = 0;
	DIR *d = opendir(path);
	while (d != NULL && readdir(d) != NULL) {
		n++;
	}
	if (d != NULL) {
		closedir(d);
	}
	return d != NULL ? n : -1;
}

/* Another thread's name, as musl sets and gets it: through /proc. */
static void check_thread_comm(void)
{
	pthread_t t;
	pid_t tid = 0, child;
	char name[32] = "", path[64];
	int status = -1, before = entries("/proc/self/task");
	pthread_barrier_init(&met, NULL, 2);
	pthread_create(&t, NULL, waits, &tid);
	pthread_barrier_wait(&met);
	check_rc("setname-of-another", -pthread_setname_np(t, "other-thread"), 0);
	check_text("getname-of-another", pthread_getname_np(t, name, sizeof name) == 0 && strcmp(name, "other-thread") == 0, name);
	check_rc("setname-too-long", -pthread_setname_np(t, "sixteen-bytes-it"), -ERANGE);
	pthread_setname_np(pthread_self(), "main-one");
	int fd = open("/proc/self/comm", O_RDONLY);
	ssize_t n = read(fd, name, sizeof name - 1);
	close(fd);
	name[n > 0 ? n : 0] = '\0';
	check_text("own-comm", strcmp(name, "main-one\n") == 0, name);
	struct stat st;
	snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
	check_rc("comm-stats", stat(path, &st) == 0 ? (long)(st.st_mode & 0777) : -1, 0644);
	check_rc("task-lists-both", entries("/proc/self/task") - before, 1);
	check_rc("no-such-thread", open("/proc/self/task/999999/comm", O_RDONLY), -ENOENT);
	child = fork();
	if (child == 0) {
		snprintf(path, sizeof path, "/proc/%d/task/%d/comm", getppid(), tid);
		fd = open(path, O_WRONLY);
		_exit(fd >= 0 && write(fd, "stolen", 6) >= 0);
	}
	waitpid(child, &status, 0);
	check_rc("not-another-processs", status, 0);
	pthread_barrier_wait(&met);
	pthread_join(t, NULL);
	check_that("task-has-the-dots", before >= 3 && entries("/proc/self/fd") >= 5, before);
}

/* Threads by name: minikern's own list (plan K1), which Linux has not. */
static void check_names(void)
{
	pthread_t t;
	int good = 0;
	if (access("/proc/kobjects", R_OK) != 0) {
		return;
	}
	prctl(PR_SET_NAME, "parent-name");
	pthread_create(&t, NULL, named, &good);
	pthread_join(t, NULL);
	check_text("thread-names-in-proc", good == 2, "");
	check_text("interrupts-are-named", names_seen("uart0_irq") == 1 || names_seen("nvme0_irq") == 1, "");
	check_text("a-gone-thread-is-gone", names_seen("worker:disk$0") == 0 && names_seen("parent-name") == 1, "");
}

/* formats: the first line of each file has Linux's shape. */
static void check_formats(void)
{
	char line[256];
	unsigned long kb = 0, start = 0, end = 0;
	char perms[5] = {0};
	int ok = first_line("/proc/meminfo", line, sizeof line) &&
		 sscanf(line, "MemTotal: %lu kB", &kb) == 1 && kb > 0;
	check_text("meminfo-memtotal", ok, line);
	ok = first_line("/proc/cpuinfo", line, sizeof line) && strncmp(line, "processor\t: ", 12) == 0;
	check_text("cpuinfo-processor", ok, line);
	ok = first_line("/proc/self/maps", line, sizeof line) &&
	     sscanf(line, "%lx-%lx %4s", &start, &end, perms) == 3 && end > start;
	check_text("maps-first-line", ok, line);
	ok = line_with("/proc/self/maps", "[stack]", line, sizeof line) &&
	     strstr(line, " 0      ") != NULL && strstr(line, " [stack]") != NULL;
	check_text("maps-names-the-stack", ok, line);
}

int main(void)
{
	check_start();
	check_exe();
	check_fd();
	check_formats();
	check_thread_comm();
	check_names();
	return check_result("procself");
}
