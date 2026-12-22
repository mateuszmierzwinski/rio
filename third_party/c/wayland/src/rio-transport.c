/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * rio-transport over a SOCK_SEQPACKET socket: the host's stand-in for ports
 * (see rio-transport.h).
 */
#include "rio-transport.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CONTROL_BYTES CMSG_SPACE(RIO_TRANSPORT_MAX_FDS * sizeof(int))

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
