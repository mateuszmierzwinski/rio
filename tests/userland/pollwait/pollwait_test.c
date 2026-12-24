// SPDX-License-Identifier: MIT
//
// epoll_pwait and poll wait for what they watch. A change of readiness
// elsewhere (another eventfd written a thousand times a second) must not
// end the wait with nothing; its own descriptor, the time and a signal do.
#define _GNU_SOURCE
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

static int noise, mine;
static volatile int noisy = 1;

static long now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

/* not_for_me keeps the alarm's signal from a helper thread: a signal sent
 * to the process goes to any thread that takes it, and the one that waits
 * is the one that must. */
static void not_for_me(void)
{
	sigset_t alarm_only;
	sigemptyset(&alarm_only);
	sigaddset(&alarm_only, SIGALRM);
	pthread_sigmask(SIG_BLOCK, &alarm_only, NULL);
}

/* make_noise writes an eventfd nobody here watches, every millisecond. */
static void *make_noise(void *arg)
{
	uint64_t one = 1, got;
	(void)arg;
	not_for_me();
	while (noisy) {
		write(noise, &one, sizeof one);
		read(noise, &got, sizeof got);
		usleep(1000);
	}
	return NULL;
}

/* write_mine makes the watched eventfd readable after 100 ms. */
static void *write_mine(void *arg)
{
	uint64_t one = 1;
	(void)arg;
	not_for_me();
	usleep(100000);
	write(mine, &one, sizeof one);
	return NULL;
}

static void on_alarm(int sig)
{
	(void)sig;
}

static void drain(void)
{
	uint64_t got;
	read(mine, &got, sizeof got);
}

static void check_epoll(int ep)
{
	struct epoll_event ev;
	pthread_t t;
	long began = now_ms(), rc = epoll_wait(ep, &ev, 1, 300);
	check_rc("epoll_waits_its_time_rc", rc, 0);
	check_that("epoll_waits_its_time", now_ms() - began >= 295, now_ms() - began);
	pthread_create(&t, NULL, write_mine, NULL);
	began = now_ms();
	check_rc("epoll_sees_its_own", epoll_wait(ep, &ev, 1, 2000), 1);
	check_that("epoll_sees_its_own_soon", now_ms() - began < 400, now_ms() - began);
	pthread_join(t, NULL);
	drain();
	alarm(1);
	began = now_ms();
	check_rc("epoll_for_ever_ends_at_a_signal", epoll_wait(ep, &ev, 1, -1), -EINTR);
	check_that("epoll_slept_until_it", now_ms() - began >= 900, now_ms() - began);
}

static void check_poll(void)
{
	struct pollfd p = {.fd = mine, .events = POLLIN};
	pthread_t t;
	long began = now_ms();
	check_rc("poll_waits_its_time_rc", poll(&p, 1, 300), 0);
	check_that("poll_waits_its_time", now_ms() - began >= 295, now_ms() - began);
	pthread_create(&t, NULL, write_mine, NULL);
	began = now_ms();
	check_rc("poll_sees_its_own", poll(&p, 1, 2000), 1);
	check_that("poll_sees_its_own_soon", now_ms() - began < 400, now_ms() - began);
	pthread_join(t, NULL);
	drain();
	alarm(1);
	check_rc("poll_for_ever_ends_at_a_signal", poll(&p, 1, -1), -EINTR);
}

int main(void)
{
	struct sigaction sa = {.sa_handler = on_alarm};
	struct epoll_event ev = {.events = EPOLLIN};
	int ep = epoll_create1(0);
	pthread_t t;
	check_start();
	sigaction(SIGALRM, &sa, NULL);
	noise = eventfd(0, 0);
	mine = eventfd(0, EFD_NONBLOCK);
	check_rc("epoll_ctl", epoll_ctl(ep, EPOLL_CTL_ADD, mine, &ev), 0);
	pthread_create(&t, NULL, make_noise, NULL);
	check_epoll(ep);
	check_poll();
	noisy = 0;
	pthread_join(t, NULL);
	return check_result("pollwait");
}
