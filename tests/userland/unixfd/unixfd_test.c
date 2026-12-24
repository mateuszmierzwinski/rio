// SPDX-License-Identifier: MIT
//
// Descriptors in flight over unix sockets (SCM_RIGHTS), and sendmsg and
// recvmsg with all of their buffers. What is checked is what a program
// that passes its files to another relies on: the file arrives with the
// bytes it was sent with, outlives its sender's close, is let go when
// nobody takes it, and a message that lies about itself is refused.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define MANY 8

/* What one recvmsg gave: its bytes, its files, its flags. */
struct got {
	char text[64];
	long bytes;
	int fd[MANY];
	int fds;
	int flags;
};

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

/* send_with sends text with n descriptors in one SCM_RIGHTS message. */
static long send_with(int s, const char *text, const int *fd, int n, int flags)
{
	char control[CMSG_SPACE(sizeof(int) * MANY)] = {0};
	struct iovec io = {(void *)text, strlen(text)};
	struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1};
	if (n > 0) {
		struct cmsghdr *c = (struct cmsghdr *)control;
		m.msg_control = control;
		m.msg_controllen = CMSG_SPACE(sizeof(int) * n);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(sizeof(int) * n);
		memcpy(CMSG_DATA(c), fd, sizeof(int) * n);
	}
	return result(sendmsg(s, &m, flags));
}

/* receive is one recvmsg with room for `room` descriptors. */
static struct got receive(int s, int room, int flags)
{
	char control[CMSG_SPACE(sizeof(int) * MANY)] = {0};
	struct got g = {0};
	struct iovec io = {g.text, sizeof g.text - 1};
	struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = room > 0 ? control : NULL,
			   .msg_controllen = room > 0 ? CMSG_LEN(sizeof(int) * room) : 0};
	g.bytes = result(recvmsg(s, &m, flags));
	g.flags = m.msg_flags;
	for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c != NULL; c = CMSG_NXTHDR(&m, c)) {
		if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
			g.fds = (int)((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
			memcpy(g.fd, CMSG_DATA(c), sizeof(int) * g.fds);
		}
	}
	return g;
}

static int reads_as(int fd, const char *want)
{
	char buf[32] = {0};
	return read(fd, buf, sizeof buf - 1) == (ssize_t)strlen(want) && strcmp(buf, want) == 0;
}

static void check_a_file_crosses(void)
{
	int s[2], p[2];
	struct got g;
	puts("# a file crosses, and outlives its sender's descriptor");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	pipe(p);
	check_rc("send", send_with(s[0], "hi", &p[0], 1, 0), 2);
	close(p[0]);
	g = receive(s[1], MANY, 0);
	check_that("arrives-with-its-bytes", g.bytes == 2 && g.fds == 1 && strcmp(g.text, "hi") == 0, g.bytes);
	write(p[1], "through", 7);
	check_that("is-the-same-file", g.fds == 1 && reads_as(g.fd[0], "through"), g.fds);
	check_that("not-close-on-exec", g.fds == 1 && (fcntl(g.fd[0], F_GETFD) & FD_CLOEXEC) == 0, 0);
	close(g.fd[0]), close(p[1]), close(s[0]), close(s[1]);
}

static void check_every_buffer(void)
{
	int s[2];
	char a[8] = {0}, b[8] = {0};
	struct iovec out[4] = {{"ab", 2}, {"", 0}, {"cde", 3}, {"f", 1}};
	struct iovec in[2] = {{a, 4}, {b, 7}};
	struct msghdr mo = {.msg_iov = out, .msg_iovlen = 4}, mi = {.msg_iov = in, .msg_iovlen = 2};
	puts("# every buffer of the vector");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	check_rc("sendmsg-all-buffers", result(sendmsg(s[0], &mo, 0)), 6);
	check_rc("recvmsg-scatters", result(recvmsg(s[1], &mi, 0)), 6);
	check_that("in-order", strcmp(a, "abcd") == 0 && strcmp(b, "ef") == 0, 0);
	close(s[0]), close(s[1]);
}

/* What Linux joins and what it keeps apart: bytes with no files run on into
 * the first piece that has some; a receive ends with that piece. */
static void check_boundaries(void)
{
	int s[2], p[2], q[2];
	struct got g;
	puts("# which bytes a file arrives with");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	pipe(p), pipe(q);
	send_with(s[0], "xx", NULL, 0, 0);
	send_with(s[0], "aa", &p[0], 1, 0);
	send_with(s[0], "bb", &q[0], 1, 0);
	send_with(s[0], "zz", NULL, 0, 0);
	g = receive(s[1], MANY, 0);
	check_that("plain-runs-into-the-first", g.bytes == 4 && strcmp(g.text, "xxaa") == 0 && g.fds == 1, g.bytes);
	write(p[1], "p", 1);
	check_that("with-the-first-file", g.fds == 1 && reads_as(g.fd[0], "p"), 0);
	g = receive(s[1], MANY, 0);
	check_that("the-second-apart", g.bytes == 2 && strcmp(g.text, "bb") == 0 && g.fds == 1, g.bytes);
	write(q[1], "q", 1);
	check_that("with-the-second-file", g.fds == 1 && reads_as(g.fd[0], "q"), 0);
	g = receive(s[1], MANY, 0);
	check_that("the-rest-without", g.bytes == 2 && strcmp(g.text, "zz") == 0 && g.fds == 0, g.bytes);
	close(s[0]), close(s[1]);
}

/* A file read past with no room for it is let go: the pipe's last writer
 * was the one in flight, so its reader then sees the end. */
static void check_untaken_is_let_go(void)
{
	int s[2], p[2];
	char c;
	puts("# a file nobody takes");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	pipe(p);
	send_with(s[0], "d", &p[1], 1, 0);
	close(p[1]);
	check_rc("plain-read", result(read(s[1], &c, 1)), 1);
	check_rc("nothing-more", receive(s[1], MANY, MSG_DONTWAIT).bytes, -EAGAIN);
	check_rc("its-pipe-ends", result(read(p[0], &c, 1)), 0);
	pipe(p);
	send_with(s[0], "e", &p[1], 1, 0);
	close(p[1]);
	close(s[1]); /* closed with the file still in flight */
	check_rc("dropped-at-close", result(read(p[0], &c, 1)), 0);
	close(s[0]);
}

static void check_room_and_cloexec(void)
{
	int s[2], p[2], three[3];
	struct got g;
	puts("# less room than files, and close-on-exec");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	pipe(p);
	three[0] = p[0], three[1] = p[1], three[2] = p[0];
	check_rc("send-three", send_with(s[0], "3", three, 3, 0), 1);
	g = receive(s[1], 1, MSG_CMSG_CLOEXEC);
	check_that("one-fits", g.fds == 1 && (g.flags & MSG_CTRUNC) != 0, g.fds);
	check_that("close-on-exec", g.fds == 1 && (fcntl(g.fd[0], F_GETFD) & FD_CLOEXEC) != 0, 0);
	close(s[0]), close(s[1]);
}

static void check_a_socket_crosses(void)
{
	int a[2], b[2];
	struct got g;
	char c = 0;
	puts("# a socket over a socket, and datagrams");
	socketpair(AF_UNIX, SOCK_STREAM, 0, a);
	socketpair(AF_UNIX, SOCK_STREAM, 0, b);
	send_with(a[0], "s", &b[1], 1, 0);
	close(b[1]);
	g = receive(a[1], MANY, 0);
	write(b[0], "k", 1);
	check_that("the-socket-works", g.fds == 1 && read(g.fd[0], &c, 1) == 1 && c == 'k', g.fds);
	close(a[0]), close(a[1]), close(b[0]);
	socketpair(AF_UNIX, SOCK_DGRAM, 0, a);
	pipe(b);
	check_rc("datagram-send", send_with(a[0], "dg", &b[0], 1, 0), 2);
	g = receive(a[1], MANY, 0);
	write(b[1], "w", 1);
	check_that("datagram-file", g.bytes == 2 && g.fds == 1 && reads_as(g.fd[0], "w"), g.fds);
	close(a[0]), close(a[1]);
}

/* A control message of `claimed` bytes in a buffer of `room`, handed to the
 * kernel as it is. */
static long send_lying(int s, size_t claimed, size_t room, void *control)
{
	struct iovec io = {"x", 1};
	struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = control, .msg_controllen = room};
	struct cmsghdr *c = control;
	if (control != NULL && room >= sizeof *c && (unsigned long)control > 4096) {
		c->cmsg_level = SOL_SOCKET, c->cmsg_type = SCM_RIGHTS, c->cmsg_len = claimed;
	}
	return result(syscall(SYS_sendmsg, s, &m, MSG_DONTWAIT)); /* past libc, which reads the control data itself */
}

static void check_refusals(void)
{
	static char control[CMSG_SPACE(sizeof(int) * 300)];
	int s[2], bad = 987, ok = 0;
	puts("# refused");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	check_rc("a-descriptor-not-open", send_with(s[0], "x", &bad, 1, 0), -EBADF);
	check_rc("a-negative-descriptor", send_with(s[0], "x", &(int){-1}, 1, 0), -EBADF);
	check_rc("a-length-past-the-buffer", send_lying(s[0], CMSG_LEN(sizeof(int) * 4), CMSG_LEN(sizeof(int)), control),
		 -EINVAL);
	check_rc("a-length-shorter-than-a-header", send_lying(s[0], 3, CMSG_SPACE(sizeof(int)), control), -EINVAL);
	check_rc("more-than-a-message-carries",
		 send_lying(s[0], CMSG_LEN(sizeof(int) * 254), CMSG_SPACE(sizeof(int) * 254), control), -EINVAL);
	check_rc("control-nowhere", send_lying(s[0], 0, CMSG_SPACE(sizeof(int)), (void *)8), -EFAULT);
	check_rc("nothing-was-sent", receive(s[1], MANY, MSG_DONTWAIT).bytes, -EAGAIN);
	check_rc("still-works", send_with(s[0], "y", &ok, 1, 0), 1);
	close(s[0]), close(s[1]);
}

static void check_not_waiting(void)
{
	int s[2], sent = 0;
	char block[512];
	puts("# a socket that will not wait");
	memset(block, 'n', sizeof block);
	socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, s);
	while (sent < 100000 && send(s[0], block, sizeof block, 0) > 0)
		sent++;
	check_that("a-full-socket-says-again", sent > 0 && sent < 100000 && errno == EAGAIN, sent);
	check_rc("with-files-too", send_with(s[0], "f", &s[1], 1, 0), -EAGAIN);
	close(s[0]), close(s[1]);
}

static void check_a_datagram_to_a_stream(void)
{
	struct sockaddr_un name = {.sun_family = AF_UNIX, .sun_path = "\0rio-unixfd-test"};
	socklen_t len = sizeof(sa_family_t) + 16;
	int l = socket(AF_UNIX, SOCK_STREAM, 0), d = socket(AF_UNIX, SOCK_DGRAM, 0);
	puts("# a datagram to a stream's name");
	check_rc("bind", result(bind(l, (struct sockaddr *)&name, len)), 0);
	listen(l, 1);
	check_rc("refused-by-kind", result(sendto(d, "x", 1, 0, (struct sockaddr *)&name, len)), -ECONNREFUSED);
	close(l), close(d);
}

/* Only here: the limit on files in flight (Linux bounds an ordinary user by
 * RLIMIT_NOFILE and root not at all). Every message carries the receiving
 * socket eight times; none is received. Closing both ends then leaves
 * sockets that only their own queued files hold, which the kernel must find
 * and let go before it refuses anybody for the limit. */
static void check_in_flight_is_bounded(void)
{
	struct utsname u;
	int s[2], eight[MANY], sent = 0;
	long rc = 0;
	uname(&u);
	if (strcmp(u.sysname, "minikern") != 0)
		return;
	puts("# files in flight are bounded");
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	for (int i = 0; i < MANY; i++)
		eight[i] = s[1];
	while (sent < 1000 && (rc = send_with(s[0], "b", eight, MANY, MSG_DONTWAIT)) == 1)
		sent++;
	check_that("the-limit-is-met", sent == 128 && rc == -ETOOMANYREFS, sent);
	close(s[1]), close(s[0]); /* a ring nothing can reach: each socket held only by files waiting in it */
	socketpair(AF_UNIX, SOCK_STREAM, 0, s);
	for (int i = 0; i < MANY; i++)
		eight[i] = s[1];
	check_rc("the-unreachable-are-let-go", send_with(s[0], "b", eight, MANY, MSG_DONTWAIT), 1);
	close(s[0]), close(s[1]);
}

int main(void)
{
	check_start();
	check_a_file_crosses();
	check_every_buffer();
	check_boundaries();
	check_untaken_is_let_go();
	check_room_and_cloexec();
	check_a_socket_crosses();
	check_refusals();
	check_not_waiting();
	check_a_datagram_to_a_stream();
	check_in_flight_is_bounded();
	return check_result("unixfd");
}
