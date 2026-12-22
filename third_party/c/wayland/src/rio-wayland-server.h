/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * rio-wayland-server — what RIO adds to libwayland-server's interface (plan
 * E4.8): a client that came through kernel ports (rio-transport.h's
 * rio_transport_accept), whose messages come in on one descriptor and go out
 * on another, and which has no socket to ask for credentials.
 */
#ifndef RIO_WAYLAND_SERVER_H
#define RIO_WAYLAND_SERVER_H

struct wl_client;
struct wl_display;

/* As wl_client_create, for a port's client: in_fd is what it receives on (the
 * event loop polls it), out_fd what it sends on; the client owns both on
 * success, the caller on failure (NULL). Its credentials read as nobody's. */
struct wl_client *wl_client_create_rio(struct wl_display *display, int in_fd, int out_fd);

#endif
