// SPDX-License-Identifier: MIT
//
// The program under test while KDL stops and restarts the machine: a thread
// spinning on every hart, checking that its own arithmetic and registers are
// what they were, and a line twice a second. After five seconds it enters
// the debugger itself, through /dev/rio-test, and then ends; or, with KDLSPIN
// in its environment, hangs the kernel with its lock held.
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define THREADS 4
#define TESTDEV_DEBUGGER _IO('R', 3)
#define TESTDEV_HANG _IO('R', 4)

static volatile int stop;

static void *spin(void *arg)
{
	unsigned long n = (unsigned long)arg, sum = 0, again = 0;
	double half = 0.5;
	(void)arg;
	while (!stop) {
		for (unsigned long i = 1; i < 10000; i++) {
			sum += i * n;
			half = half * 1.0 + 0.0;
		}
		again += 49995000ul * n;
	}
	return (void *)(unsigned long)(sum == again && half == 0.5);
}

/* For the debugger's `areas` and `area <id>`: three pages, uncached, in
 * frames of their own (kernel/testarea.h). The first is mapped. */
struct testarea_make {
	unsigned long bytes;
	unsigned lock, cache, id, real;
};

static void make_an_area(int fd)
{
	struct testarea_make m = {3 * 4096, 1, 1, 0, 0};
	if (fd >= 0 && ioctl(fd, _IOWR('R', 7, struct testarea_make), &m) == 0) {
		mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, (off_t)m.id << 30);
		printf("spin: area %u\n", m.id);
	}
	/* And a driver's memory of 8 KiB in one run (TESTAREA_DRIVER_MEMORY). */
	struct testarea_do {
		unsigned id, op;
		unsigned long offset, value, pad;
	} d = {0, 11, 1, 8192, 0};
	if (fd >= 0 && ioctl(fd, _IOWR('R', 8, struct testarea_do), &d) == 0) {
		printf("spin: driver memory %u\n", d.id);
	}
}

int main(void)
{
	pthread_t t[THREADS];
	void *good;
	long all = 1;
	setvbuf(stdout, NULL, _IOLBF, 0);
	int fd = open("/dev/rio-test", O_RDWR);
	make_an_area(fd);
	for (long i = 0; i < THREADS; i++) {
		pthread_create(&t[i], NULL, spin, (void *)(i + 1));
	}
	for (int i = 0; i < 20; i++) {
		printf("spin: %d\n", i);
		usleep(500000);
	}
	if (fd >= 0 && getenv("KDLSPIN") != NULL) {
		printf("spin: hangs the kernel\n");
		ioctl(fd, TESTDEV_HANG);
	}
	if (fd >= 0) {
		printf("spin: asks for the debugger\n");
		ioctl(fd, TESTDEV_DEBUGGER);
		printf("spin: came back\n");
	}
	stop = 1;
	for (int i = 0; i < THREADS; i++) {
		pthread_join(t[i], &good);
		all = all && good != NULL;
	}
	printf("spin: done, %s\n", all ? "all as it was" : "SOMETHING CHANGED");
	return all ? 0 : 1;
}
