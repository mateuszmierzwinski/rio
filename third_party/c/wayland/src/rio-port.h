/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * rio-port — minikern's message ports (plan X1.3, kernel/src/kernel/ports.h)
 * as rio-transport uses them: one message out or in, and the handshake that
 * makes a Wayland connection out of a named port.
 *
 * A connection is two private ports, one each way. The client opens the named
 * port to send, makes its reply port and sends it there (RIO_PORT_HELLO, one
 * handle); the server makes a port for that client and sends it back on the
 * reply port (RIO_PORT_WELCOME, one handle). Each side then receives on its
 * own port and sends on the other's. A port sent as a handle arrives as a
 * descriptor that can only send to it, so neither side can read the other's.
 */
#ifndef RIO_WAYLAND_PORT_H
#define RIO_WAYLAND_PORT_H

#include <stddef.h>
#include <sys/types.h>

#define RIO_PORT_HELLO 0x574c4331u	/* "WLC1" */
#define RIO_PORT_WELCOME 0x574c5331u	/* "WLS1" */
#define RIO_PORT_MESSAGE_MAX 65536u	/* the kernel's most in one message */
#define RIO_PORT_HANDLES_MAX 28

/* One message out on a port, never waiting (the descriptor is O_NONBLOCK).
 * 0, or -1 with errno; ENOTTY: fd is no port. */
int rio_port_send(int fd, unsigned int code, const void *data, size_t bytes, const int *fds, int nfds);

/* One message in: its bytes into buf (room cap), its descriptors into fds
 * (room for nroom), its code into *code. The bytes, 0 at the end, or -1 with
 * errno (ENOTTY: no port; EMSGSIZE: it does not fit, and stays queued). */
ssize_t rio_port_receive(int fd, unsigned int *code, void *buf, size_t cap, int *fds, int nroom, int *nfds);

/* Opens /dev/port/<name> for sending (write) or receiving. -1 with errno. */
int rio_port_open_named(const char *name, int receive);

/* A new private port, its receiving descriptor. -1 with errno. */
int rio_port_new(void);

#endif
