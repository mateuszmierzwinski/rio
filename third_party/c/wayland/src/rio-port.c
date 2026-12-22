/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * rio-port — see rio-port.h.
 */
#include "rio-port.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>

/* The kernel's numbers and shape (kernel/src/kernel/ports.h). */
#define PORT_SEND 0x4020b701u
#define PORT_RECEIVE 0xc020b702u

struct port_message {
	uint32_t code;
	uint32_t bytes;
	uint64_t data;
	uint32_t handles;
	uint32_t flags;
	uint64_t handle;
};

int rio_port_send(int fd, unsigned int code, const void *data, size_t bytes, const int *fds, int nfds) {
	struct port_message m = {.code = code, .bytes = (uint32_t)bytes, .data = (uint64_t)(uintptr_t)data,
				 .handles = (uint32_t)nfds, .handle = (uint64_t)(uintptr_t)fds};
	int rc;
	if (bytes > RIO_PORT_MESSAGE_MAX || nfds < 0 || nfds > RIO_PORT_HANDLES_MAX) {
		errno = EMSGSIZE;
		return -1;
	}
	do {
		rc = ioctl(fd, PORT_SEND, &m);
	} while (rc < 0 && errno == EINTR);
	return rc < 0 ? -1 : 0;
}

ssize_t rio_port_receive(int fd, unsigned int *code, void *buf, size_t cap, int *fds, int nroom, int *nfds) {
	struct port_message m = {.bytes = (uint32_t)(cap < RIO_PORT_MESSAGE_MAX ? cap : RIO_PORT_MESSAGE_MAX),
				 .data = (uint64_t)(uintptr_t)buf, .handles = (uint32_t)nroom,
				 .handle = (uint64_t)(uintptr_t)fds};
	int rc;
	*nfds = 0;
	do {
		rc = ioctl(fd, PORT_RECEIVE, &m);
	} while (rc < 0 && errno == EINTR);
	if (rc <= 0)
		return rc; /* 0: the end */
	*code = m.code;
	*nfds = (int)m.handles;
	return (ssize_t)m.bytes;
}

int rio_port_open_named(const char *name, int receive) {
	char path[96];
	int n = snprintf(path, sizeof path, "/dev/port/%s", name);
	if (n < 0 || (size_t)n >= sizeof path || strchr(name, '/') != NULL) {
		errno = EINVAL;
		return -1;
	}
	return open(path, (receive ? O_RDONLY : O_WRONLY) | O_CLOEXEC | O_NONBLOCK);
}

int rio_port_new(void) {
	return open("/dev/port-new", O_RDWR | O_CLOEXEC | O_NONBLOCK);
}
