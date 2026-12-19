// SPDX-License-Identifier: MIT
//
// K2.4 to K2.8: areas (docs/kernel/areas.md), made through /dev/rio-test
// (minikern.testdev, kernel/testarea.h): mapped by a program and by the
// kernel, shared by fork, seen past the caches as a device sees them, freed
// by the last holder and at their owner's end, and contiguous ones after
// memory was cut to pieces. "cycles" as argument: how many for K2.8.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define PAGE 4096L
#define MIB (1024L * 1024L)

enum { NO_LOCK, FULL_LOCK, CONTIGUOUS };
enum { CACHED, UNCACHED };
enum { DELETE, HOLD, LET_GO, KERNEL_READ, KERNEL_WRITE, DEVICE_READ, DEVICE_WRITE, FOR_DEVICE, FOR_CPU, RUNS, DMA, DRIVER_MEMORY };

struct make {
	uint64_t bytes;
	uint32_t lock, cache, id, real;
};
struct act {
	uint32_t id, op;
	uint64_t offset, value, pad;
};

static int dev, real;

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

/* make returns an area's id, or the error. */
static long make(long bytes, int lock, int cache)
{
	struct make m = {(uint64_t)bytes, (uint32_t)lock, (uint32_t)cache, 0, 0};
	long rc = result(ioctl(dev, _IOWR('R', 7, struct make), &m));
	real = (int)m.real;
	return rc == 0 ? (long)m.id : rc;
}

static long act(long id, int op, long offset, uint64_t *value)
{
	struct act a = {(uint32_t)id, (uint32_t)op, (uint64_t)offset, value != NULL ? *value : 0, 0};
	long rc = result(ioctl(dev, _IOWR('R', 8, struct act), &a));
	if (value != NULL) {
		*value = a.value;
	}
	return rc;
}

static volatile uint64_t *map(long id, long bytes, int prot, long inside)
{
	return mmap(NULL, (size_t)bytes, prot, MAP_SHARED, dev, ((off_t)id << 30) + inside);
}

/* kb is a line of /proc/meminfo. */
static long kb(const char *name)
{
	char line[128];
	long found = -1;
	FILE *f = fopen("/proc/meminfo", "r");
	while (f != NULL && fgets(line, sizeof line, f) != NULL) {
		if (strncmp(line, name, strlen(name)) == 0) {
			found = atol(line + strlen(name) + 1);
		}
	}
	fclose(f);
	return found;
}

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static uint64_t word_of(long id, int op, long offset)
{
	uint64_t v = 0;
	return act(id, op, offset, &v) == 0 ? v : ~0ull;
}

/* ── mapping ────────────────────────────────────────────────────────────── */

static void check_mapping(int lock, int cache, const char *what)
{
	long id = make(5 * PAGE, lock, cache);
	uint64_t v = 0x1234;
	printf("# %s\n", what);
	check_that("make", id > 0, id);
	volatile uint64_t *p = map(id, 5 * PAGE, PROT_READ | PROT_WRITE, 0);
	check_that("mmap", p != MAP_FAILED, result((long)p));
	int zero = 1;
	for (long i = 0; i < 5 * PAGE / 8; i++) {
		zero &= p[i] == 0;
	}
	check_rc("starts-as-zeroes", zero, 1);
	p[PAGE / 8 * 3] = 77;
	if (lock == NO_LOCK) {
		check_rc("the-kernel-does-not-map-it", act(id, KERNEL_READ, 0, &v), -ENOMEM);
	} else {
		check_rc("the-kernel-sees-a-write", (long)word_of(id, KERNEL_READ, 3 * PAGE), 77);
		act(id, KERNEL_WRITE, 4 * PAGE + 8, &v);
		check_rc("and-is-seen", (long)p[PAGE / 8 * 4 + 1], 0x1234);
	}
	volatile uint64_t *second = map(id, PAGE, PROT_READ, 3 * PAGE);
	check_rc("a-second-mapping-inside", (long)second[0], 77);
	int status = -1;
	pid_t child = fork();
	if (child == 0) {
		p[1] = 88; /* shared, not copied */
		_exit(p[PAGE / 8 * 3] == 77 ? 0 : 1);
	}
	waitpid(child, &status, 0);
	check_rc("fork-shares-it", status == 0 && p[1] == 88, 1);
	check_rc("delete-while-mapped", act(id, DELETE, 0, NULL), 0);
	p[2] = 99;
	check_rc("it-is-still-there", p[2] == 99 && second[0] == 77, 1);
	munmap((void *)p, 5 * PAGE);
	check_rc("by-the-other-mapping-too", (long)second[0], 77);
	munmap((void *)second, PAGE);
	check_rc("then-it-is-gone", act(id, DELETE, 0, NULL), -ENOENT);
}

/* A driver's memory (C0.2). Its last word holds its own address: written by
 * the kernel, and there for a device without a sync. */
static void check_driver_memory(long bytes, int one_run, const char *what)
{
	struct act a = {0, DRIVER_MEMORY, (uint64_t)one_run, (uint64_t)bytes, 0};
	uint64_t runs = 0;
	long last = (bytes + PAGE - 1) / PAGE * PAGE - 8;
	printf("# %s\n", what);
	check_rc("allocate", result(ioctl(dev, _IOWR('R', 8, struct act), &a)), 0);
	uint64_t seen = word_of(a.id, DEVICE_READ, last);
	check_that("a-device-finds-the-kernels-word", seen % PAGE == PAGE - 8 && seen >> 32 < 16, (long)seen);
	check_rc("runs", act(a.id, RUNS, 0, &runs), 0);
	check_that("in-one-piece-if-asked", !one_run || runs == 1, (long)runs);
	struct act none = {0, DRIVER_MEMORY, 0, 0, 0};
	check_rc("free", result(ioctl(dev, _IOWR('R', 8, struct act), &none)), 0);
	check_rc("it-is-gone", act(a.id, RUNS, 0, &runs), -ENOENT);
	struct act huge = {0, DRIVER_MEMORY, 0, (1ul << 30) + 1, 0};
	check_rc("too-much", result(ioctl(dev, _IOWR('R', 8, struct act), &huge)), -EINVAL);
}

static void check_refusals(void)
{
	long id = make(2 * PAGE, FULL_LOCK, CACHED);
	printf("# refusals\n");
	check_rc("make-nothing", make(0, FULL_LOCK, CACHED), -EINVAL);
	check_rc("make-too-much", make((1L << 30) + 1, FULL_LOCK, CACHED), -EINVAL);
	check_rc("make-negative", make(-1, FULL_LOCK, CACHED), -EINVAL);
	check_rc("make-uncached-no-lock", make(PAGE, NO_LOCK, UNCACHED), -EINVAL);
	check_rc("make-no-such-mode", make(PAGE, 7, CACHED), -EINVAL);
	check_rc("map-past-the-end", map(id, 3 * PAGE, PROT_READ, 0) == MAP_FAILED ? -errno : 0, -EINVAL);
	check_rc("map-from-past-the-end", map(id, PAGE, PROT_READ, 2 * PAGE) == MAP_FAILED ? -errno : 0, -EINVAL);
	check_rc("map-executable", map(id, PAGE, PROT_READ | PROT_EXEC, 0) == MAP_FAILED ? -errno : 0, -EACCES);
	check_rc("map-nothing-there", map(id + 12345, PAGE, PROT_READ, 0) == MAP_FAILED ? -errno : 0, -EINVAL);
	check_rc("delete", act(id, DELETE, 0, NULL), 0);
}

/* ── as a device sees it (K2.6) ─────────────────────────────────────────── */

static void check_device(void)
{
	long cached = make(PAGE, FULL_LOCK, CACHED), uncached = make(PAGE, FULL_LOCK, UNCACHED);
	uint64_t size = PAGE, v = 2222;
	volatile uint64_t *c = map(cached, PAGE, PROT_READ | PROT_WRITE, 0), *u = map(uncached, PAGE, PROT_READ | PROT_WRITE, 0);
	int stale = 0, fresh = 0, direct = 0;
	printf("# a device, %s\n", real ? "past the caches" : "which sees the caches here");
	for (long i = 0; i < PAGE / 8; i += 8) { // one word a cache line
		c[i] = (uint64_t)i + 1;
		stale += word_of(cached, DEVICE_READ, i * 8) != (uint64_t)i + 1;
		act(cached, FOR_DEVICE, i * 8, &size);
		fresh += word_of(cached, DEVICE_READ, i * 8) == (uint64_t)i + 1;
		u[i] = (uint64_t)i + 7;
		__sync_synchronize();
		direct += word_of(uncached, DEVICE_READ, i * 8) == (uint64_t)i + 7;
	}
	check_rc("after-a-sync-the-device-sees-it", fresh, 64);
	check_rc("uncached-needs-none", direct, 64);
	if (real) {
		check_that("without-a-sync-it-does-not", stale > 48, stale); // a cache may write some back early
	}
	act(uncached, DEVICE_WRITE, 64, &v);
	check_rc("the-device-writes-uncached", (long)u[8], 2222);
	(void)c[8];
	act(cached, DEVICE_WRITE, 64, &v);
	size = PAGE;
	act(cached, FOR_CPU, 0, &size);
	check_rc("the-device-writes-cached-and-a-sync", (long)c[8], 2222);
	munmap((void *)c, PAGE);
	munmap((void *)u, PAGE);
	act(cached, DELETE, 0, NULL);
	act(uncached, DELETE, 0, NULL);
}

/* ── a real device (K2.6): the SoC's DMA controller ─────────────────────── */

#define WORDS (PAGE / 8)
#define LINE 8 /* words */

static void fill(volatile uint64_t *p, uint64_t with)
{
	for (long i = 0; i < WORDS; i++) {
		p[i] = with + (uint64_t)i;
	}
	__sync_synchronize();
}

/* lines counts the cache lines of p that hold what fill gave them. */
static long lines(volatile uint64_t *p, uint64_t with)
{
	long n = 0;
	for (long i = 0; i < WORDS; i += LINE) {
		long right = 0;
		for (long w = i; w < i + LINE; w++) {
			right += p[w] == with + (uint64_t)w;
		}
		n += right == LINE;
	}
	return n;
}

static long copy(long from, long to)
{
	uint64_t target = (uint64_t)to;
	return act(from, DMA, 0, &target);
}

/* A round trip: the CPU writes a, the controller copies a to b, the CPU reads
 * b. Returns how many of 64 lines came through, with and without the syncs. */
static long round_trip(long a, long b, int sync_out, int sync_in, uint64_t with)
{
	uint64_t size = PAGE;
	volatile uint64_t *from = map(a, PAGE, PROT_READ | PROT_WRITE, 0), *to = map(b, PAGE, PROT_READ | PROT_WRITE, 0);
	long came;
	fill(to, 0xffffffff00000000u); /* both ends are in the caches, and b is written */
	act(b, FOR_DEVICE, 0, &size);
	(void)lines(to, 0); /* and read again: clean lines, which a device's write leaves stale */
	fill(from, with);
	if (sync_out) {
		act(a, FOR_DEVICE, 0, &size);
	}
	long rc = copy(a, b);
	if (sync_in) {
		act(b, FOR_CPU, 0, &size);
	}
	came = rc == 0 ? lines(to, with) : rc;
	munmap((void *)from, PAGE);
	munmap((void *)to, PAGE);
	return came;
}

/* This controller looks in the caches, and what goes past them misses it: an
 * uncached area is for a device that does not look (areas.md 2.3). Shown on
 * cached areas, where a sync can then bring the two together. */
static void check_past_the_caches(long a, long b)
{
	uint64_t size = PAGE, v;
	long early = 0, synced = 0, old = 0, fresh = 0;
	round_trip(a, b, 1, 1, 1000);
	round_trip(a, b, 1, 0, 5000); /* the controller has just written b */
	for (long i = 0; i < WORDS; i += LINE) {
		early += word_of(b, DEVICE_READ, i * 8) == 5000 + (uint64_t)i;
	}
	act(b, FOR_CPU, 0, &size);
	for (long i = 0; i < WORDS; i += LINE) {
		synced += word_of(b, DEVICE_READ, i * 8) == 5000 + (uint64_t)i;
		v = 9000 + (uint64_t)i;
		act(a, DEVICE_WRITE, i * 8, &v); /* past the caches, over what the controller has read */
	}
	copy(a, b);
	for (long i = 0; i < WORDS; i += LINE) {
		old += word_of(b, KERNEL_READ, i * 8) == 5000 + (uint64_t)i;
		fresh += word_of(b, KERNEL_READ, i * 8) == 9000 + (uint64_t)i;
	}
	printf("# of 64 lines it wrote, memory has %ld before a flush and %ld after; of 64 written past the caches it reads %ld, and %ld as they were\n", early, synced, fresh, old);
	check_rc("a-flush-brings-it-to-memory", synced, 64);
}

static void check_dma(void)
{
	long a = make(PAGE, FULL_LOCK, CACHED), b = make(PAGE, FULL_LOCK, CACHED);
	long whole = 0, out = 0, in = 0, none = 0;
	printf("# the DMA controller\n");
	if (copy(a, b) == -ENOENT) {
		printf("# there is none here\n");
		return;
	}
	for (uint64_t n = 1; n <= 100; n++) {
		whole += round_trip(a, b, 1, 1, n << 20);
		out += round_trip(a, b, 1, 0, n << 24);
		in += round_trip(a, b, 0, 1, n << 26);
		none += round_trip(a, b, 0, 0, n << 28);
	}
	printf("# of 6400 lines with only the sync before %ld, only the one after %ld, without any %ld\n", out, in, none);
	check_rc("round-trip-with-both-syncs", whole, 6400);
	check_past_the_caches(a, b);
	act(a, DELETE, 0, NULL);
	act(b, DELETE, 0, NULL);
}

/* ── the end of an owner (K2.7) ─────────────────────────────────────────── */

static void check_owner_ends(void)
{
	long before = kb("Areas:"), held = 0;
	int status, out[2];
	printf("# an owner that ends\n");
	pipe(out);
	pid_t child = fork();
	if (child == 0) {
		long ids[8];
		for (int i = 0; i < 8; i++) {
			ids[i] = make(MIB, i % 2 == 0 ? FULL_LOCK : CONTIGUOUS, i % 4 == 0 ? UNCACHED : CACHED);
			volatile uint64_t *p = map(ids[i], MIB, PROT_READ | PROT_WRITE, 0);
			p[i] = 1;
		}
		act(ids[3], HOLD, 0, NULL); /* a device is at work on one */
		write(out[1], &ids[3], sizeof ids[3]);
		pause();
	}
	read(out[0], &held, sizeof held);
	check_rc("eight-mib-more", kb("Areas:") - before, 8192);
	kill(child, SIGKILL);
	waitpid(child, &status, 0);
	check_rc("killed", WTERMSIG(status), SIGKILL);
	check_rc("only-the-held-one-stays", kb("Areas:") - before, 1024);
	check_rc("it-is-whole", (long)word_of(held, KERNEL_READ, 24), 1);
	check_rc("the-device-lets-go", act(held, LET_GO, 0, NULL), 0);
	check_rc("nothing-stays", kb("Areas:") - before, 0);
	close(out[0]);
	close(out[1]);
}

/* ── contiguous, when memory is in pieces (K2.4) ────────────────────────── */

static void check_contiguous(void)
{
	// 48 MiB stay whole: 32 are the reserve a program cannot have, on a 2 GiB machine.
	long bytes = (kb("MemFree:") - 48 * 1024) * 1024, made = 0, ids[512];
	uint64_t runs = 0;
	double start = now();
	long elsewhere = getenv("AREAS_NO_POOL") != NULL;
	printf("# contiguous: %ld MiB in pieces\n", bytes / MIB);
	char *p = bytes <= 0 || bytes > 3000 * MIB ? MAP_FAILED : mmap(NULL, (size_t)bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (p == MAP_FAILED) {
		printf("# too much memory to cut up here; only the pool is tried\n");
	} else {
		madvise(p, (size_t)bytes, MADV_NOHUGEPAGE);
		for (long at = 0; at < bytes; at += PAGE) {
			p[at] = 1;
		}
		printf("# filled after %.1f s\n", now() - start);
		for (long at = 0; at < bytes; at += 2 * PAGE) {
			madvise(p + at, PAGE, MADV_DONTNEED); /* every other page is free */
		}
		printf("# cut up after %.1f s\n", now() - start);
	}
	double longest = 0;
	do {
		double before = now();
		ids[made] = make(4 * MIB, CONTIGUOUS, CACHED);
		longest = now() - before > longest ? now() - before : longest;
	} while (ids[made] > 0 && ++made < 512);
	printf("# made after %.1f s, the longest took %.2f\n", now() - start, longest);
	printf("# %ld areas of 4 MiB were had\n", made);
	if (made > 0) {
		act(ids[0], RUNS, 0, &runs);
		check_rc("in-one-piece", (long)runs, 1);
	}
	check_that(elsewhere ? "without-a-pool-fewer" : "four-mib-in-one-piece", elsewhere ? made < 16 : made >= 16, made);
	while (made > 0) {
		act(ids[--made], DELETE, 0, NULL);
	}
	if (p != MAP_FAILED) {
		munmap(p, (size_t)bytes);
	}
	printf("# given back after %.1f s\n", now() - start);
	check_rc("the-pool-is-whole-again", kb("ContigTotal:") - kb("ContigFree:"), 0);
}

/* ── many lives (K2.8) ──────────────────────────────────────────────────── */

/* one_round makes, maps, writes and deletes `cycles` areas; returns how many
 * went wrong. */
static long one_round(long cycles, uint32_t *rng)
{
	long bad = 0;
	for (long n = 0; n < cycles; n++) {
		*rng = *rng * 1664525u + 1013904223u;
		int lock = (int)(*rng >> 16) % 3, cache = lock == NO_LOCK ? CACHED : (int)(*rng >> 24) & 1;
		long bytes = ((*rng >> 8) % 64 + 1) * PAGE, id = make(bytes, lock, cache);
		volatile uint64_t *p = id > 0 ? map(id, bytes, PROT_READ | PROT_WRITE, 0) : MAP_FAILED;
		if (p == MAP_FAILED) {
			bad++;
			continue;
		}
		p[bytes / 8 - 1] = (uint64_t)n;
		bad += lock != NO_LOCK && word_of(id, KERNEL_READ, bytes - 8) != (uint64_t)n;
		bad += act(id, DELETE, 0, NULL) != 0;
		munmap((void *)p, (size_t)bytes);
	}
	return bad;
}

/* Free memory is the whole machine's, and others use it meanwhile. What leaks
 * is gone after every round, so one round that loses nothing clears it. */
static void check_cycles(long cycles)
{
	uint32_t rng = 7;
	long areas = kb("Areas:"), lost = 64, bad = one_round(500, &rng); /* takes what the kernel then keeps */
	printf("# %ld cycles of mixed modes\n", cycles);
	for (int round = 0; round < 3 && lost >= 64; round++) {
		long before = kb("MemFree:");
		bad += one_round(cycles, &rng);
		lost = before - kb("MemFree:");
		printf("# round %d: %ld kB less free than before\n", round + 1, lost);
	}
	check_rc("every-cycle-right", bad, 0);
	check_rc("no-area-is-left", kb("Areas:") - areas, 0);
	check_rc("the-pool-is-whole", kb("ContigTotal:") - kb("ContigFree:"), 0);
	check_that("no-memory-is-lost", lost < 64, lost);
}

int main(int argc, char **argv)
{
	check_start();
	dev = open("/dev/rio-test", O_RDWR | O_CLOEXEC);
	if (dev < 0) {
		printf("there is no /dev/rio-test here\n");
		return check_result("areas");
	}
	check_mapping(NO_LOCK, CACHED, "no lock");
	check_mapping(FULL_LOCK, CACHED, "full lock");
	check_mapping(FULL_LOCK, UNCACHED, "full lock, uncached");
	check_mapping(CONTIGUOUS, CACHED, "contiguous");
	check_mapping(CONTIGUOUS, UNCACHED, "contiguous, uncached");
	check_driver_memory(5 * PAGE - 100, 0, "driver memory in pages");
	check_driver_memory(MIB, 1, "driver memory in one run");
	check_refusals();
	check_device();
	check_dma();
	check_owner_ends();
	check_contiguous();
	check_cycles(argc > 1 ? atol(argv[1]) : 10000);
	return check_result("areas");
}
