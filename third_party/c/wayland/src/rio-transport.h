/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * rio-transport — how libwayland's connections move bytes and descriptors on
 * RIO (plan E4.8): whole messages, each up to RIO_TRANSPORT_MAX_BYTES bytes
 * and RIO_TRANSPORT_MAX_FDS descriptors, in order. On the board this is a
 * pair of kernel ports (plan X1.3, rio-port.h); on the host a SOCK_SEQPACKET
 * socket, which keeps message boundaries and carries descriptors the same
 * way. Send and receive take either: a descriptor the port ioctls refuse
 * (ENOTTY) is a socket. Upstream's byte-stream ring buffers sit above it
 * unchanged.
 */
#ifndef RIO_WAYLAND_TRANSPORT_H
#define RIO_WAYLAND_TRANSPORT_H

#include <stddef.h>
#include <sys/types.h>
#include <sys/uio.h>

#define RIO_TRANSPORT_MAX_BYTES 4096 /* WL_MAX_MESSAGE_SIZE */
#define RIO_TRANSPORT_MAX_FDS 28

/* Exported from the library: displayd and the tests call these. */
#define RIO_TRANSPORT_EXPORT __attribute__((visibility("default")))

/* One message: the iovecs' bytes (at least one, at most the maximum) and
 * nfds descriptors, never waiting. The bytes sent, or -1 with errno (EAGAIN
 * when the other side's queue is full). The descriptors stay the caller's. */
RIO_TRANSPORT_EXPORT ssize_t rio_transport_send(int fd, const struct iovec *iov, int iovcnt, const int *fds, int nfds);

/* One whole message into buf (cap at least RIO_TRANSPORT_MAX_BYTES), its
 * descriptors (close-on-exec) into fds (room for RIO_TRANSPORT_MAX_FDS),
 * their count into *nfds; never waiting. The bytes, 0 at the end (the other
 * side gone), or -1 with errno (EAGAIN: nothing waits). */
RIO_TRANSPORT_EXPORT ssize_t rio_transport_receive(int fd, void *buf, size_t cap, int *fds, int *nfds);

/* The named port a Wayland server listens on, and clients connect to. */
#define RIO_TRANSPORT_DISPLAY_PORT "core.servers.display.wayland"

/* A client's connection through named port `name` (rio-port.h's handshake):
 * fds[0] the client's own port, to receive on (what it polls), fds[1] the
 * server's port for this client, to send on. Waits up to two seconds for the
 * server's answer. 0, or -1 with errno: ENOENT/ENXIO no such port, EACCES not
 * a member, EPIPE no server receiving, ETIMEDOUT or EPROTO no proper answer. */
RIO_TRANSPORT_EXPORT int rio_transport_connect(const char *name, int fds[2]);

/* The server's end of named port `name`, non-blocking: its descriptor (poll it
 * for clients), or -1 with errno. */
RIO_TRANSPORT_EXPORT int rio_transport_listen(const char *name);

/* One client accepted from the listener: fds[0] the server's port for it (to
 * receive on), fds[1] the client's port (to send on). 0, or -1 with errno:
 * EAGAIN nobody waits; EPROTO a malformed hello, thrown away whole (the next
 * call takes the next one). Never waits. */
RIO_TRANSPORT_EXPORT int rio_transport_accept(int listener, int fds[2]);

/* A connected pair, for a server and a client in one process (tests) or for
 * a server handing one end to a program it starts. 0, or -1 with errno. */
RIO_TRANSPORT_EXPORT int rio_transport_pair(int fds[2]);

#endif
