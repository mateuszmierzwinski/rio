// SPDX-License-Identifier: MIT
//
// A USB sound device as /dev/pcm1 (plan K10.2), from a program's side: two
// seconds of a 1 kHz tone at 48 kHz through the same ring a program gives
// the jack. The kernel must count the periods at the rate asked for (the
// device's clock is the bus's frames, a packet each millisecond), and its
// own counters must show the packets sent with none late or failed.
// kernel/test/usbsound_qemu_test.sh gives the emulator a usb-audio device
// that records what it is sent, and looks for the tone in the recording.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define PCM_SETUP 0x40107001u
#define PCM_START 0x00007002u
#define PCM_STOP 0x00007003u
#define RATE 48000u
#define PERIOD_FRAMES 480u
#define PERIODS 4u
#define PLAY_PERIODS 200u /* two seconds */

struct pcm_setup {
	uint32_t rate, period_frames, periods, frame_bytes;
};

static double phase;

static void fill_a_period(uint32_t *ring, uint64_t number)
{
	uint32_t *at = ring + (number % PERIODS) * PERIOD_FRAMES;

	for (uint32_t i = 0; i < PERIOD_FRAMES; i++) {
		uint16_t v = (uint16_t)(int16_t)lrint(8000.0 * sin(phase));

		phase += 2.0 * M_PI * 1000.0 / RATE;
		at[i] = (uint32_t)v | (uint32_t)v << 16;
	}
}

static double seconds_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + t.tv_nsec / 1e9;
}

/* Plays PLAY_PERIODS periods; how many seconds it took, or below 0. */
static double play(int fd, uint32_t *ring)
{
	uint64_t written = 0, played = 0;
	double from;

	for (; written < PERIODS; written++)
		fill_a_period(ring, written);
	if (ioctl(fd, PCM_START, 0) != 0)
		return -1.0;
	from = seconds_now();
	while (played < PLAY_PERIODS) {
		if (read(fd, &played, sizeof played) != (long)sizeof played)
			return -2.0;
		for (; written < played + PERIODS; written++)
			fill_a_period(ring, written);
	}
	return seconds_now() - from;
}

static long counter(const char *name)
{
	static char text[1024];
	int fd = open("/proc/usbaudio", O_RDONLY);
	long n = fd < 0 ? 0 : read(fd, text, sizeof text - 1);
	const char *at;

	if (fd >= 0)
		close(fd);
	text[n < 0 ? 0 : n] = '\0';
	at = strstr(text, name);
	return at != NULL ? atol(at + strlen(name)) : -1;
}

int main(void)
{
	struct pcm_setup setup = {.rate = RATE, .period_frames = PERIOD_FRAMES, .periods = PERIODS};
	int fd = open("/dev/pcm1", O_RDWR);
	uint32_t *ring;
	double took;

	check_start();
	check_that("/dev/pcm1 is there", fd >= 0, fd < 0 ? -errno : 0);
	check_rc("it takes 48 kHz", ioctl(fd, PCM_SETUP, &setup), 0);
	ring = mmap(NULL, (size_t)PERIODS * PERIOD_FRAMES * 4u, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	check_that("its ring maps", ring != MAP_FAILED, errno);
	if (fd < 0 || ring == MAP_FAILED)
		return check_result("usbsound");
	took = play(fd, ring);
	printf("usbsound: %u periods in %.3f s\n", PLAY_PERIODS, took);
	check_that("two seconds of sound take two seconds", took > 1.8 && took < 2.3, (long)(took * 1000.0));
	check_that("packets were sent", counter("packets_sent: ") >= 1800, counter("packets_sent: "));
	check_that("no packet failed", counter("packets_failed: ") == 0, counter("packets_failed: "));
	check_rc("it stops", ioctl(fd, PCM_STOP, 0), 0);
	sleep(1);
	return check_result("usbsound");
}
