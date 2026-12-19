// SPDX-License-Identifier: MIT
//
// A descriptor closed by one thread while another sleeps in a call on it. The
// call goes on with the file it started with: what is written afterwards
// arrives, a time limit ends it, and nobody is handed freed memory. What was
// freed is taken again at once (other pipes), so that a use of it shows.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define ROUNDS 20

struct call {
	int fd;
	long rc;
	char byte;
};

static void *reads(void *arg)
{
	struct call *c = arg;
	c->rc = read(c->fd, &c->byte, 1);
	c->rc = c->rc < 0 ? -errno : c->rc;
	return NULL;
}

/* others takes the memory that a close gave back, and gives it up again. */
static void others(void)
{
	int p[16][2];
	for (int i = 0; i < 16; i++) {
		pipe(p[i]);
	}
	for (int i = 0; i < 16; i++) {
		close(p[i][0]);
		close(p[i][1]);
	}
}

/* ends makes a connected pair: what one writes, the other reads. */
typedef void (*ends)(int *reader, int *writer);

static void a_pipe(int *reader, int *writer)
{
	int p[2];
	pipe(p);
	*reader = p[0];
	*writer = p[1];
}

static void a_socket(int *reader, int *writer)
{
	struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = "/tmp/closing.sock"};
	int door = socket(AF_UNIX, SOCK_STREAM, 0);
	unlink(at.sun_path);
	bind(door, (struct sockaddr *)&at, sizeof at);
	listen(door, 1);
	*writer = socket(AF_UNIX, SOCK_STREAM, 0);
	connect(*writer, (struct sockaddr *)&at, sizeof at);
	*reader = accept(door, NULL, NULL);
	close(door);
	unlink(at.sun_path);
}

static void check_read(const char *what, ends make)
{
	int right = 0, wrote = 0, writer;
	long last = 0;
	for (int i = 0; i < ROUNDS; i++) {
		struct call c = {0};
		pthread_t t;
		make(&c.fd, &writer);
		pthread_create(&t, NULL, reads, &c);
		usleep(20000);
		close(c.fd);
		others();
		wrote += write(writer, "x", 1) == 1;
		close(writer);
		pthread_join(t, NULL);
		right += c.rc == 1 && c.byte == 'x';
		last = c.rc;
	}
	printf("# a read of %s closed under it (the last gave %ld)\n", what, last);
	check_rc("the-write-arrives", wrote, ROUNDS);
	check_rc("and-the-read-has-it", right, ROUNDS);
}

static void *polls(void *arg)
{
	struct call *c = arg;
	struct pollfd p = {.fd = c->fd, .events = POLLIN};
	c->rc = poll(&p, 1, 200);
	return NULL;
}

static void check_poll(void)
{
	int ended = 0, writer;
	for (int i = 0; i < ROUNDS; i++) {
		struct call c = {0};
		pthread_t t;
		a_pipe(&c.fd, &writer);
		pthread_create(&t, NULL, polls, &c);
		usleep(5000);
		close(c.fd);
		others();
		close(writer);
		pthread_join(t, NULL);
		ended += c.rc == 0 || c.rc == 1;
	}
	printf("# a poll\n");
	check_rc("ends", ended, ROUNDS);
}

/* A process ended while its threads sleep in such reads leaves nothing: the
 * other end of each pipe sees that nobody reads any more. */
static void check_exit(void)
{
	int status, gone = 0;
	printf("# an exit under a sleeping read\n");
	for (int i = 0; i < ROUNDS; i++) {
		int p[2];
		a_pipe(&p[0], &p[1]);
		pid_t child = fork();
		if (child == 0) {
			struct call c = {.fd = p[0]};
			pthread_t t;
			pthread_create(&t, NULL, reads, &c);
			usleep(5000);
			close(p[0]); /* the sleeping read is now the only holder */
			_exit(7);
		}
		close(p[0]);
		waitpid(child, &status, 0);
		gone += WEXITSTATUS(status) == 7 && write(p[1], "x", 1) == -1 && errno == EPIPE;
		close(p[1]);
	}
	check_rc("nobody-holds-it", gone, ROUNDS);
}

/* ── the GPU's node: a wait for a sync object ───────────────────────────── */

struct syncobj_wait {
	uint64_t handles;
	int64_t timeout;
	uint32_t count, flags, first, pad;
	uint64_t deadline;
};
struct pair {
	uint32_t a, b;
};

static void *waits(void *arg)
{
	struct call *c = arg;
	struct pair p = {0, 0};
	struct timespec now;
	ioctl(c->fd, _IOWR('d', 0xbf, struct pair), &p);
	clock_gettime(CLOCK_MONOTONIC, &now);
	struct syncobj_wait w = {.handles = (uintptr_t)&p.a, .count = 1, .flags = 2,
		.timeout = now.tv_sec * 1000000000LL + now.tv_nsec + 60000000};
	c->rc = ioctl(c->fd, _IOWR('d', 0xc3, struct syncobj_wait), &w) == 0 ? 0 : -errno;
	return NULL;
}

static void check_gpu(void)
{
	int right = 0;
	for (int i = 0; i < ROUNDS; i++) {
		struct call c = {.fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC)};
		pthread_t t;
		if (c.fd < 0) {
			printf("# no GPU here\n");
			return;
		}
		pthread_create(&t, NULL, waits, &c);
		usleep(20000);
		close(c.fd);
		others();
		pthread_join(t, NULL);
		right += c.rc == -ETIME;
	}
	printf("# a wait for a sync object\n");
	check_rc("ends-by-its-time", right, ROUNDS);
}

/* ── no descriptor left ─────────────────────────────────────────────────── */

/* leave lets the process have n more descriptors. */
static void leave(int n)
{
	struct rlimit l;
	int next = dup(0);
	close(next);
	getrlimit(RLIMIT_NOFILE, &l);
	l.rlim_cur = (rlim_t)(next + n);
	setrlimit(RLIMIT_NOFILE, &l);
}

static int a_pair(void)
{
	int p[2];
	return socketpair(AF_UNIX, SOCK_STREAM, 0, p);
}

static int one_pipe(void)
{
	int p[2];
	return pipe(p);
}

static int a_terminal(void)
{
	return open("/dev/ptmx", O_RDWR | O_NOCTTY);
}

static int one_socket(void)
{
	return socket(AF_UNIX, SOCK_STREAM, 0);
}

/* refused asks often, so that memory given back twice is taken twice. */
static int refused(int (*ask)(void))
{
	int n = 0;
	for (int i = 0; i < 200; i++) {
		n += ask() == -1 && errno == EMFILE;
	}
	return n;
}

static void check_full(void)
{
	struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = "/tmp/closing.sock"};
	struct rlimit before;
	char byte = 0;
	int door = socket(AF_UNIX, SOCK_STREAM, 0), here = socket(AF_UNIX, SOCK_STREAM, 0), there;
	printf("# no descriptor left\n");
	getrlimit(RLIMIT_NOFILE, &before);
	unlink(at.sun_path);
	bind(door, (struct sockaddr *)&at, sizeof at);
	listen(door, 4);
	connect(here, (struct sockaddr *)&at, sizeof at);
	leave(1);
	check_rc("pipe-with-one-left", refused(one_pipe), 200);
	check_rc("socketpair-with-one-left", refused(a_pair), 200);
	leave(0);
	check_rc("pipe", refused(one_pipe), 200);
	check_rc("socket", refused(one_socket), 200);
	check_rc("terminal", refused(a_terminal), 200);
	check_rc("accept", accept(door, NULL, NULL) == -1 ? errno : 0, EMFILE);
	setrlimit(RLIMIT_NOFILE, &before);
	others();
	there = accept(door, NULL, NULL);
	check_that("the-connection-still-waits", there >= 0, there);
	check_rc("and-works", write(here, "y", 1) == 1 && read(there, &byte, 1) == 1 && byte == 'y', 1);
	close(there);
	close(here);
	close(door);
	unlink(at.sun_path);
}

/* ── socketpair ─────────────────────────────────────────────────────────── */

static long pair_error(int domain, int type, int protocol)
{
	int p[2];
	long rc = socketpair(domain, type, protocol, p);
	if (rc == 0) {
		close(p[0]);
		close(p[1]);
	}
	return rc == -1 ? -errno : rc;
}

static void check_socketpair(void)
{
	int p[2], status = -1, d[2];
	char buf[8] = "";
	printf("# socketpair\n");
	check_rc("stream", socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, p), 0);
	check_rc("close-on-exec", fcntl(p[0], F_GETFD) == FD_CLOEXEC && fcntl(p[1], F_GETFD) == FD_CLOEXEC, 1);
	pid_t child = fork();
	if (child == 0) {
		close(p[0]);
		read(p[1], buf, 2);
		buf[0]++;
		write(p[1], buf, 2);
		_exit(0);
	}
	close(p[1]);
	write(p[0], "ax", 2);
	check_rc("a-child-answers", read(p[0], buf, 8) == 2 && buf[0] == 'b' && buf[1] == 'x', 1);
	waitpid(child, &status, 0);
	check_rc("then-the-end", read(p[0], buf, 8), 0);
	check_rc("write-to-nobody", write(p[0], "x", 1) == -1 ? errno : 0, EPIPE);
	close(p[0]);
	check_rc("datagrams", socketpair(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0, d), 0);
	write(d[0], "one", 3);
	write(d[0], "three", 5);
	write(d[1], "back", 4);
	check_rc("each-by-itself", read(d[1], buf, 8) == 3 && read(d[1], buf, 8) == 5 && read(d[0], buf, 8) == 4, 1);
	check_rc("then-nothing", read(d[1], buf, 8) == -1 ? errno : 0, EAGAIN);
	close(d[1]);
	check_rc("a-datagram-to-nobody", write(d[0], "x", 1) == -1 ? errno : 0, ECONNREFUSED);
	close(d[0]);
	check_rc("internet", pair_error(AF_INET, SOCK_STREAM, 0), -EOPNOTSUPP);
	check_rc("bad-pointer", syscall(SYS_socketpair, AF_UNIX, SOCK_STREAM, 0, 8) == -1 ? errno : 0, EFAULT);
}

int main(void)
{
	check_start();
	signal(SIGPIPE, SIG_IGN);
	mkdir("/tmp", 01777); /* an empty root has none */
	check_read("a pipe", a_pipe);
	check_read("a socket", a_socket);
	check_poll();
	check_exit();
	check_gpu();
	check_socketpair();
	check_full();
	return check_result("closing");
}
