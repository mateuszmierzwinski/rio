/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * rio-transport over minikern's ports (rio-port.h), or over a SOCK_SEQPACKET
 * socket where a descriptor is no port (see rio-transport.h).
 */
#include "rio-transport.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "rio-port.h"

#define CONNECT_WAIT_MS 2000

#define CONTROL_BYTES CMSG_SPACE(RIO_TRANSPORT_MAX_FDS * sizeof(int))

/* The iovecs' bytes in one buffer, as a port takes them: their count, or -1
 * past the most a message holds. */
static ssize_t gather(const struct iovec *iov, int iovcnt, char *buf) {
	size_t n = 0;
	for (int i = 0; i < iovcnt; i++) {
		if (iov[i].iov_len > RIO_TRANSPORT_MAX_BYTES - n)
			return -1;
		memcpy(buf + n, iov[i].iov_base, iov[i].iov_len);
		n += iov[i].iov_len;
	}
	return (ssize_t)n;
}

/* One message on a port: the bytes sent, -1 with errno, or -2 for a
 * descriptor that is no port (the socket's turn). */
static ssize_t port_send(int fd, const struct iovec *iov, int iovcnt, const int *fds, int nfds) {
	char buf[RIO_TRANSPORT_MAX_BYTES];
	ssize_t n = gather(iov, iovcnt, buf);
	if (n < 0) {
		errno = EMSGSIZE;
		return -1;
	}
	if (rio_port_send(fd, 0, buf, (size_t)n, fds, nfds) == 0)
		return n;
	return errno == ENOTTY ? -2 : -1;
}

ssize_t rio_transport_send(int fd, const struct iovec *iov, int iovcnt, const int *fds, int nfds) {
	union {
		char buf[CONTROL_BYTES];
		struct cmsghdr align;
	} control;
	struct msghdr msg = {.msg_iov = (struct iovec *)iov, .msg_iovlen = (size_t)iovcnt};
	ssize_t len;
	if (nfds < 0 || nfds > RIO_TRANSPORT_MAX_FDS) {
		errno = EINVAL;
		return -1;
	}
	len = port_send(fd, iov, iovcnt, fds, nfds);
	if (len != -2)
		return len;
	if (nfds > 0) {
		struct cmsghdr *c = (struct cmsghdr *)control.buf;
		memset(&control, 0, sizeof control);
		c->cmsg_level = SOL_SOCKET, c->cmsg_type = SCM_RIGHTS, c->cmsg_len = CMSG_LEN((size_t)nfds * sizeof(int));
		memcpy(CMSG_DATA(c), fds, (size_t)nfds * sizeof(int));
		msg.msg_control = control.buf, msg.msg_controllen = CMSG_SPACE((size_t)nfds * sizeof(int));
	}
	do {
		len = sendmsg(fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
	} while (len < 0 && errno == EINTR);
	return len;
}

/* The descriptors a message carried, into fds; a message that carried more
 * than fds has room for (or was cut short) has every one closed. */
static ssize_t socket_receive(int fd, void *buf, size_t cap, int *fds, int *nfds);

static int take_fds(struct msghdr *msg, int *fds, int *nfds) {
	int bad = (msg->msg_flags & (MSG_CTRUNC | MSG_TRUNC)) != 0;
	*nfds = 0;
	for (struct cmsghdr *c = CMSG_FIRSTHDR(msg); c != NULL; c = CMSG_NXTHDR(msg, c)) {
		size_t n = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		const unsigned char *data = CMSG_DATA(c);
		for (size_t i = 0; c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS && i < n; i++) {
			int got;
			memcpy(&got, data + i * sizeof(int), sizeof got);
			if (bad || *nfds == RIO_TRANSPORT_MAX_FDS) {
				close(got);
				bad = 1;
			} else {
				fds[(*nfds)++] = got;
			}
		}
	}
	return bad ? -1 : 0;
}

ssize_t rio_transport_receive(int fd, void *buf, size_t cap, int *fds, int *nfds) {
	unsigned int code;
	ssize_t got = rio_port_receive(fd, &code, buf, cap, fds, RIO_TRANSPORT_MAX_FDS, nfds);
	if (got >= 0 || errno != ENOTTY)
		return got; /* a port's answer: EMSGSIZE leaves an oversized message queued, and the caller gives up */
	return socket_receive(fd, buf, cap, fds, nfds);
}

/* One whole message from a SOCK_SEQPACKET socket (the host's stand-in). */
static ssize_t socket_receive(int fd, void *buf, size_t cap, int *fds, int *nfds) {
	union {
		char buf[CONTROL_BYTES];
		struct cmsghdr align;
	} control;
	struct iovec iov = {.iov_base = buf, .iov_len = cap};
	struct msghdr msg = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = control.buf,
			     .msg_controllen = sizeof control.buf};
	ssize_t len;
	do {
		len = recvmsg(fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
	} while (len < 0 && errno == EINTR);
	if (len >= 0 && take_fds(&msg, fds, nfds) != 0) {
		for (int i = 0; i < *nfds; i++)
			close(fds[i]);
		*nfds = 0;
		errno = EMSGSIZE; /* a message past the limits: refused whole */
		return -1;
	}
	return len;
}

int rio_transport_pair(int fds[2]) {
	return socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds);
}

/* ── the handshake (rio-port.h) ─────────────────────────────────────────── */

static void close_all(const int *fds, int n) {
	for (int i = 0; i < n; i++)
		close(fds[i]);
}

/* The server's welcome on the client's own port: its one handle, or -1. */
static int await_welcome(int reply) {
	struct pollfd p = {.fd = reply, .events = POLLIN};
	unsigned int code = 0;
	int fds[RIO_PORT_HANDLES_MAX], n = 0;
	char buf[16];
	if (poll(&p, 1, CONNECT_WAIT_MS) != 1) {
		errno = ETIMEDOUT;
		return -1;
	}
	if (rio_port_receive(reply, &code, buf, sizeof buf, fds, RIO_PORT_HANDLES_MAX, &n) < 0)
		return -1;
	if (code != RIO_PORT_WELCOME || n != 1) {
		close_all(fds, n);
		errno = EPROTO;
		return -1;
	}
	return fds[0];
}

int rio_transport_connect(const char *name, int fds[2]) {
	int tx = rio_port_open_named(name, 0), reply, rc, saved;
	if (tx < 0)
		return -1;
	reply = rio_port_new();
	rc = reply < 0 ? -1 : rio_port_send(tx, RIO_PORT_HELLO, NULL, 0, &reply, 1);
	saved = errno;
	close(tx);
	fds[1] = rc == 0 ? await_welcome(reply) : -1;
	saved = rc == 0 ? errno : saved;
	if (fds[1] < 0) {
		if (reply >= 0)
			close(reply);
		errno = saved;
		return -1;
	}
	fds[0] = reply;
	return 0;
}

int rio_transport_listen(const char *name) {
	return rio_port_open_named(name, 1);
}

/* Room for anything the kernel lets a sender put in one message, so that no
 * hello can be too big to take and stay queued, blocking those after it. */
static char hello_room[RIO_PORT_MESSAGE_MAX];

int rio_transport_accept(int listener, int fds[2]) {
	unsigned int code = 0;
	int got[RIO_PORT_HANDLES_MAX], n = 0, mine;
	if (rio_port_receive(listener, &code, hello_room, sizeof hello_room, got, RIO_PORT_HANDLES_MAX, &n) < 0)
		return -1;
	if (code != RIO_PORT_HELLO || n != 1) {
		close_all(got, n);
		errno = EPROTO;
		return -1;
	}
	mine = rio_port_new();
	if (mine < 0 || rio_port_send(got[0], RIO_PORT_WELCOME, NULL, 0, &mine, 1) != 0) {
		if (mine >= 0)
			close(mine);
		close(got[0]);
		return -1;
	}
	fds[0] = mine, fds[1] = got[0];
	return 0;
}
