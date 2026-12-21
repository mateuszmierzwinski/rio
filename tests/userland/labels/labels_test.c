// SPDX-License-Identifier: MIT
//
// A process's labels (E2.12, display-plan.md §10.2): each appears with the
// access it names and goes with it. minikern only: Linux has no
// /proc/<pid>/labels. Needs /dev/fb0 (the display on, or minikern.vfb).
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define FB "/dev/fb0"
#define PAGE 4096

/* labels_of reads /proc/<pid>/labels (0: self) into out, "" when empty. */
static void labels_of(pid_t pid, char *out, size_t room)
{
	char path[64];
	ssize_t n;
	int fd;
	if (pid == 0) {
		snprintf(path, sizeof path, "/proc/self/labels");
	} else {
		snprintf(path, sizeof path, "/proc/%d/labels", (int)pid);
	}
	out[0] = '\0';
	fd = open(path, O_RDONLY);
	if (fd < 0) {
		snprintf(out, room, "open errno %d", errno);
		return;
	}
	n = read(fd, out, room - 1);
	out[n > 0 ? n : 0] = '\0';
	close(fd);
}

/* expect checks this process's labels, newline-separated, against want. */
static void expect(const char *name, const char *want)
{
	char have[128];
	labels_of(0, have, sizeof have);
	check_text(name, strcmp(have, want) == 0, have[0] != '\0' ? have : "(none)");
}

static long write_labels(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY);
	long rc;
	if (fd < 0) {
		return -errno;
	}
	rc = write(fd, text, strlen(text));
	rc = rc < 0 ? -errno : rc;
	close(fd);
	return rc;
}

static void descriptors(void)
{
	int fd = open(FB, O_RDONLY);
	check_that("fb0 opens read-only", fd >= 0, fd < 0 ? errno : 0);
	expect("read-only open: display-reader", "display-reader\n");
	close(fd);
	expect("closed: no labels", "");
	fd = open(FB, O_RDWR);
	check_that("fb0 opens read-write", fd >= 0, fd < 0 ? errno : 0);
	expect("read-write open: display", "display\n");
	close(fd);
	expect("closed again: no labels", "");
}

/* A mapping keeps the label after its descriptor is closed, and loses it
 * with munmap. */
static void mapping(int flags, int prot, const char *name, const char *want)
{
	int fd = open(FB, flags);
	void *p = fd >= 0 ? mmap(NULL, PAGE, prot, MAP_SHARED, fd, 0) : MAP_FAILED;
	char label[128];
	check_that(name, p != MAP_FAILED, p == MAP_FAILED ? errno : 0);
	if (fd >= 0) {
		close(fd);
	}
	snprintf(label, sizeof label, "%s, fd closed: %.*s", name, (int)strcspn(want, "\n"), want);
	expect(label, want);
	if (p != MAP_FAILED) {
		munmap(p, PAGE);
	}
	expect("unmapped: no labels", "");
}

static void listening(void)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	int s = socket(AF_INET, SOCK_STREAM, 0);
	check_that("bind", bind(s, (struct sockaddr *)&a, sizeof a) == 0, errno);
	expect("bound, not listening: no labels", "");
	check_that("listen", listen(s, 1) == 0, errno);
	expect("listening: listener", "listener\n");
	close(s);
	expect("socket closed: no labels", "");
}

/* The child sees the inherited mark, cannot write its parent's labels, and
 * reports through its exit status. */
static int child_checks(pid_t parent)
{
	char have[128], path[64];
	int bad = 0;
	labels_of(0, have, sizeof have);
	bad |= strcmp(have, "desktop\n") != 0;
	snprintf(path, sizeof path, "/proc/%d/labels", (int)parent);
	bad |= (write_labels(path, "-desktop") >= 0) << 1;
	snprintf(path, sizeof path, "/proc/%d/labels", (int)getpid());
	bad |= (write_labels(path, "-desktop") != 8) << 2;
	labels_of(0, have, sizeof have);
	bad |= (strcmp(have, "") != 0) << 3;
	return bad;
}

static void desktop_mark(void)
{
	int status = 0;
	pid_t child;
	check_rc("claiming display is refused", write_labels("/proc/self/labels", "display"), -EINVAL);
	check_rc("junk is refused", write_labels("/proc/self/labels", "desk"), -EINVAL);
	check_rc("desktop is taken", write_labels("/proc/self/labels", "desktop\n"), 8);
	expect("marked: desktop", "desktop\n");
	child = fork();
	if (child == 0) {
		_exit(child_checks(getppid()));
	}
	waitpid(child, &status, 0);
	check_that("child: inherited, own pid writable, parent's refused", WIFEXITED(status) && WEXITSTATUS(status) == 0,
		   WIFEXITED(status) ? WEXITSTATUS(status) : -1);
	expect("the child's change is its own", "desktop\n");
	check_rc("-desktop is taken", write_labels("/proc/self/labels", "-desktop"), 8);
	expect("unmarked: no labels", "");
}

/* Another process's labels are read through its pid. */
static void another(void)
{
	char have[128];
	int ready[2];
	char byte;
	pid_t child;
	pipe(ready);
	child = fork();
	if (child == 0) {
		int fd = open(FB, O_RDONLY);
		(void)fd;
		write(ready[1], "x", 1);
		pause();
		_exit(0);
	}
	read(ready[0], &byte, 1);
	labels_of(child, have, sizeof have);
	check_text("another's labels by pid", strcmp(have, "display-reader\n") == 0, have);
	kill(child, SIGKILL);
	waitpid(child, NULL, 0);
}

int main(void)
{
	check_start();
	expect("at start: no labels", "");
	descriptors();
	mapping(O_RDONLY, PROT_READ, "mmap read-only", "display-reader\n");
	mapping(O_RDWR, PROT_READ | PROT_WRITE, "mmap read-write", "display\n");
	mapping(O_RDWR, PROT_READ, "mmap read-only of a read-write fd", "display-reader\n");
	listening();
	desktop_mark();
	another();
	return check_result("labels");
}
