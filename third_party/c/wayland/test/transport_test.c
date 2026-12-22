/*
 * Copyright © 2026 Matt Mierzwinski (RIO)
 * SPDX-License-Identifier: MIT
 *
 * libwayland over RIO's transport (plan E4.8): a server thread and a client
 * on a connected pair, through upstream's own client and server code. wl_shm
 * pools are memfds passed as descriptors: their pixels must arrive intact,
 * also when more descriptors wait than one message carries, and when a
 * message is larger than the server's ring has room for.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "rio-transport.h"
#include "wayland-client.h"
#include "wayland-server.h"

static int failures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c), failures++))

static struct wl_display *server;
static atomic_int buffers_seen, pixels_right;
static atomic_bool stop;

/* The server's side: every buffer a client makes is checked, once the loop
 * is idle (made, it is not yet a buffer): its first pixel must hold its
 * pool's number, as the client wrote it. */
static void check_buffer(void *data) {
	struct wl_shm_buffer *b = wl_shm_buffer_get(data);
	if (b == NULL)
		return;
	wl_shm_buffer_begin_access(b);
	pixels_right += *(const uint32_t *)wl_shm_buffer_get_data(b) == 0x52494f00u + (uint32_t)buffers_seen;
	wl_shm_buffer_end_access(b);
	buffers_seen++;
}

static void on_resource(struct wl_listener *l, void *data) {
	(void)l;
	if (strcmp(wl_resource_get_class(data), "wl_buffer") == 0)
		wl_event_loop_add_idle(wl_display_get_event_loop(server), check_buffer, data);
}

static struct wl_listener resource_listener = {.notify = on_resource};

static void on_client(struct wl_listener *l, void *data) {
	(void)l;
	wl_client_add_resource_created_listener(data, &resource_listener);
}

static struct wl_listener client_listener = {.notify = on_client};

static void *serve(void *unused) {
	struct wl_event_loop *loop = wl_display_get_event_loop(server);
	(void)unused;
	while (!stop) {
		wl_event_loop_dispatch(loop, 10);
		wl_display_flush_clients(server);
	}
	return NULL;
}

static struct wl_shm *shm;
static struct wl_registry *registry;

static void on_global(void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t version) {
	(void)data, (void)version;
	if (strcmp(iface, "wl_shm") == 0)
		shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
}

static void on_global_remove(void *data, struct wl_registry *reg, uint32_t name) { (void)data, (void)reg, (void)name; }

static const struct wl_registry_listener registry_listener = {on_global, on_global_remove};

/* A 64x64 pool whose first pixel holds `mark`, as a memfd. */
static int pool_fd(uint32_t mark) {
	int fd = memfd_create("pool", MFD_CLOEXEC);
	uint32_t *p;
	if (fd < 0 || ftruncate(fd, 64 * 64 * 4) != 0)
		return -1;
	p = mmap(NULL, 64 * 64 * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	p[0] = mark;
	munmap(p, 64 * 64 * 4);
	return fd;
}

static struct wl_buffer *buffers[64];
static struct wl_callback *syncs[3000];

/* n pools and a buffer from each, all queued before one flush. */
static void make_buffers(struct wl_display *client, int n, int first) {
	for (int i = 0; i < n; i++) {
		int fd = pool_fd(0x52494f00u + (uint32_t)(first + i));
		struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, 64 * 64 * 4);
		buffers[first + i] = wl_shm_pool_create_buffer(pool, 0, 64, 64, 256, WL_SHM_FORMAT_ARGB8888);
		wl_shm_pool_destroy(pool);
		close(fd);
	}
	wl_display_roundtrip(client);
}

int main(void) {
	int pair[2];
	struct wl_display *client;
	pthread_t thread;
	CHECK(rio_transport_pair(pair) == 0);
	server = wl_display_create();
	wl_display_init_shm(server);
	wl_display_add_client_created_listener(server, &client_listener);
	CHECK(wl_client_create(server, pair[0]) != NULL);
	pthread_create(&thread, NULL, serve, NULL);
	client = wl_display_connect_to_fd(pair[1]);
	CHECK(client != NULL);
	registry = wl_display_get_registry(client);
	wl_registry_add_listener(registry, &registry_listener, NULL);
	wl_display_roundtrip(client);
	CHECK(shm != NULL);
	make_buffers(client, 1, 0);
	CHECK(buffers_seen == 1 && pixels_right == 1);
	make_buffers(client, 40, 1); /* 40 descriptors at once: more than a message carries */
	CHECK(buffers_seen == 41 && pixels_right == 41);
	wl_display_set_max_buffer_size(client, 128 * 1024);
	for (int i = 0; i < 3000; i++)
		syncs[i] = wl_display_sync(client); /* 36 KB queued at once: nine messages, past the server's 4 KB ring */
	CHECK(wl_display_roundtrip(client) >= 0 && wl_display_get_error(client) == 0);
	printf("transport_test: %d buffers, %d right; %s\n", (int)buffers_seen, (int)pixels_right,
	       failures == 0 ? "ok" : "FAILED");
	for (int i = 0; i < 41; i++)
		wl_buffer_destroy(buffers[i]);
	for (int i = 0; i < 3000; i++)
		wl_callback_destroy(syncs[i]);
	wl_shm_destroy(shm);
	wl_registry_destroy(registry);
	wl_display_disconnect(client);
	stop = true;
	pthread_join(thread, NULL);
	wl_display_destroy(server);
	return failures != 0;
}
