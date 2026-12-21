// SPDX-License-Identifier: MIT
//
// The programs on the display pause while the monitor is away (E2.13,
// display-plan.md §10). Four children tick into pipes every 10 ms: one with
// /dev/fb0 open for writing (display), one reading it and listening, as vncd
// (display-reader, listener), one with nothing (plain), one with the desktop
// mark. Each cycle pretends an unplug and a plug through /proc/display (root,
// a monitor on the line). minikern only. Run as root.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define CYCLES 5
#define TICK_US 10000
#define PAUSE_MS 1000

enum { DRAWER, READER, PLAIN, DESKTOP, KINDS };
static const char *const kinds[KINDS] = {"drawer", "reader", "plain", "desktop"};
static const int pauses[KINDS] = {1, 0, 0, 1};

struct child {
	pid_t pid;
	int out; /* the read end: '.' a tick, 'W' a SIGWINCH */
};

static volatile sig_atomic_t winches;
static volatile sig_atomic_t chldren;

static void on_winch(int signo)
{
	(void)signo;
	winches++;
}

static void on_chld(int signo)
{
	(void)signo;
	chldren++;
}

static void sleep_ms(long ms)
{
	struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
	while (nanosleep(&t, &t) != 0 && errno == EINTR) {
	}
}

/* take_access opens what the kind is labelled by, and keeps it. */
static void take_access(int kind)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	int s;
	if (kind == DRAWER) {
		(void)open("/dev/fb0", O_RDWR);
	} else if (kind == READER) {
		(void)open("/dev/fb0", O_RDONLY);
		s = socket(AF_INET, SOCK_STREAM, 0);
		(void)bind(s, (struct sockaddr *)&a, sizeof a);
		(void)listen(s, 1);
	} else if (kind == DESKTOP) {
		int fd = open("/proc/self/labels", O_WRONLY);
		(void)write(fd, "desktop", 7);
		close(fd);
	}
}

static void tick_for_ever(int kind, int out)
{
	int told = 0;
	signal(SIGWINCH, on_winch);
	take_access(kind);
	for (;;) {
		char c = winches > told ? 'W' : '.';
		told += c == 'W';
		(void)write(out, &c, 1);
		usleep(TICK_US);
	}
}

static struct child start(int kind)
{
	struct child c;
	int p[2];
	pipe(p);
	c.pid = fork();
	if (c.pid == 0) {
		close(p[0]);
		tick_for_ever(kind, p[1]);
	}
	close(p[1]);
	fcntl(p[0], F_SETFL, O_NONBLOCK);
	c.out = p[0];
	return c;
}

/* drain counts what a child wrote since the last drain. */
static void drain(const struct child *c, long *ticks, long *winch)
{
	char buf[512];
	ssize_t n;
	*ticks = 0;
	*winch = 0;
	while ((n = read(c->out, buf, sizeof buf)) > 0) {
		for (ssize_t i = 0; i < n; i++) {
			*ticks += buf[i] == '.';
			*winch += buf[i] == 'W';
		}
	}
}

static long write_word(const char *path, const char *word)
{
	int fd = open(path, O_WRONLY);
	long rc;
	if (fd < 0) {
		return -errno;
	}
	rc = write(fd, word, strlen(word));
	rc = rc < 0 ? -errno : rc;
	close(fd);
	return rc;
}

static long say(const char *word)
{
	return write_word("/proc/display", word);
}

/* With the monitor away, a hibernation (test mode: write the image and go
 * on) freezes and thaws everything; its thaw must not let the display's
 * programs go. */
static void hibernate_while_away(const struct child *c)
{
	long ticks, winch;
	check_rc("hibernation mode test", write_word("/sys/power/disk", "test"), 4);
	check_rc("hibernate", write_word("/sys/power/state", "disk"), 4);
	check_rc("hibernation mode back to shutdown", write_word("/sys/power/disk", "shutdown"), 8);
	sleep_ms(100);
	for (int k = 0; k < KINDS; k++) {
		drain(&c[k], &ticks, &winch);
	}
	sleep_ms(PAUSE_MS);
	for (int k = 0; k < KINDS; k++) {
		char name[96];
		drain(&c[k], &ticks, &winch);
		snprintf(name, sizeof name, "after hibernating: %s %s", kinds[k], pauses[k] ? "still silent" : "ticking");
		check_that(name, pauses[k] ? ticks == 0 : ticks > PAUSE_MS / 40, ticks);
	}
}

/* listed: whether pid is on /proc/displaypause's pid line. */
static int listed(pid_t pid)
{
	char text[512], want[16];
	int fd = open("/proc/displaypause", O_RDONLY);
	ssize_t n = fd >= 0 ? read(fd, text, sizeof text - 1) : -1;
	char *line;
	if (fd >= 0) {
		close(fd);
	}
	text[n > 0 ? n : 0] = '\0';
	line = strstr(text, "pids:");
	snprintf(want, sizeof want, " %d", (int)pid);
	for (char *at = line; at != NULL && (at = strstr(at, want)) != NULL; at++) {
		char after = at[strlen(want)];
		if (after == ' ' || after == '\n' || after == '\0') {
			return 1;
		}
	}
	return 0;
}

static void no_wait_report(const struct child *c)
{
	int status = 0;
	for (int k = 0; k < KINDS; k++) {
		pid_t r = waitpid(c[k].pid, &status, WNOHANG | WUNTRACED | WCONTINUED);
		check_that("no wait report while paused", r == 0, r);
	}
}

static void while_away(const struct child *c)
{
	long ticks, winch;
	char name[96];
	for (int k = 0; k < KINDS; k++) {
		snprintf(name, sizeof name, "%s listed as paused: %s", kinds[k], pauses[k] ? "yes" : "no");
		check_that(name, listed(c[k].pid) == pauses[k], c[k].pid);
	}
	sleep_ms(100);
	for (int k = 0; k < KINDS; k++) {
		drain(&c[k], &ticks, &winch);
	}
	sleep_ms(PAUSE_MS);
	for (int k = 0; k < KINDS; k++) {
		drain(&c[k], &ticks, &winch);
		snprintf(name, sizeof name, "%s %s while away", kinds[k], pauses[k] ? "silent" : "ticking");
		check_that(name, pauses[k] ? ticks == 0 : ticks > PAUSE_MS / 40, ticks);
	}
	no_wait_report(c);
}

static void after_return(const struct child *c)
{
	long ticks, winch;
	char name[96];
	sleep_ms(300);
	for (int k = 0; k < KINDS; k++) {
		drain(&c[k], &ticks, &winch);
		snprintf(name, sizeof name, "%s ticks again", kinds[k]);
		check_that(name, ticks > 5, ticks);
		snprintf(name, sizeof name, "%s told to redraw %s", kinds[k], pauses[k] ? "once" : "never");
		check_that(name, winch == pauses[k], winch);
	}
}

int main(int argc, char **argv)
{
	struct child c[KINDS];
	int hibernate = argc > 1 && strcmp(argv[1], "hibernate") == 0;
	check_start();
	signal(SIGCHLD, on_chld);
	for (int k = 0; k < KINDS; k++) {
		c[k] = start(k);
	}
	sleep_ms(300);
	for (int i = 0; i < CYCLES; i++) {
		check_rc("unplug", say("unplug"), 6);
		while_away(c);
		if (hibernate && i == 0) {
			hibernate_while_away(c);
		}
		check_rc("plug", say("plug\n"), 5);
		after_return(c);
	}
	check_rc("a word that is neither is refused", say("unplugged"), -EINVAL);
	check_that("no SIGCHLD from any pause", chldren == 0, chldren);
	for (int k = 0; k < KINDS; k++) {
		kill(c[k].pid, SIGKILL);
		waitpid(c[k].pid, NULL, 0);
	}
	return check_result("displaypause");
}
