// SPDX-License-Identifier: MIT
//
// C7.3: the GPU's address spaces as a program makes and fills them. Without an
// argument: each request, right or wrong, and the kernel's answer, one line
// each; it judges nothing, and the output under the Linux oracle
// (refs/linux-oracle/vm.txt) is what minikern's must be. `stress <rounds>`:
// four threads that map, overlap, unmap and close in one space, and spaces
// that nobody destroys; then nothing may be left (minikern: /proc/meminfo).
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGE 4096ull
#define GENERAL 0x8000000000ull /* heaps, as DEV_QUERY tells them */
#define GENERAL_END (GENERAL + (128ull << 30))
#define PDS 0xda00000000ull
#define USC 0xe000000000ull
#define REGION_HEADERS 0xdbf0000000ull
#define BYPASS 1
#define PROTECT 2
#define CPU 4

struct create_bo {
	uint64_t size;
	uint32_t handle, pad;
	uint64_t flags;
};
struct pair {
	uint32_t handle, pad;
};
struct map {
	uint32_t vm, flags;
	uint64_t at;
	uint32_t buffer, pad;
	uint64_t offset, size;
};
struct unmap {
	uint32_t vm, pad;
	uint64_t at, size;
};

static int gpu;

static long ask(unsigned long request, void *data)
{
	return ioctl(gpu, request, data) == 0 ? 0 : -errno;
}

static long make_bo(uint64_t pages, uint64_t flags)
{
	struct create_bo a = {.size = pages * PAGE, .flags = flags};
	long rc = ask(_IOWR('d', 0x41, struct create_bo), &a);
	return rc == 0 ? (long)a.handle : rc;
}

static long close_bo(long handle)
{
	struct pair p = {(uint32_t)handle, 0};
	return ask(_IOW('d', 0x09, struct pair), &p);
}

static long make_vm(uint32_t pad)
{
	struct pair p = {0, pad};
	long rc = ask(_IOWR('d', 0x43, struct pair), &p);
	return rc == 0 ? (long)p.handle : rc;
}

static long destroy_vm(long vm, uint32_t pad)
{
	struct pair p = {(uint32_t)vm, pad};
	return ask(_IOW('d', 0x44, struct pair), &p);
}

static long map(long vm, uint64_t at, long buffer, uint64_t page, uint64_t pages)
{
	struct map a = {.vm = (uint32_t)vm, .at = at, .buffer = (uint32_t)buffer, .offset = page * PAGE, .size = pages * PAGE};
	return ask(_IOW('d', 0x45, struct map), &a);
}

static long unmap(long vm, uint64_t at, uint64_t pages)
{
	struct unmap a = {(uint32_t)vm, 0, at, pages * PAGE};
	return ask(_IOW('d', 0x46, struct unmap), &a);
}

#define SAY(call) printf("%s = %ld\n", #call, (long)(call))

static void spaces(void)
{
	long vm = make_vm(0), other = make_vm(0);
	printf("# spaces\n");
	SAY(vm > 0 && other > 0 && vm != other);
	SAY(make_vm(1));
	SAY(destroy_vm(0, 0));
	SAY(destroy_vm(12345, 0));
	SAY(destroy_vm(other, 1));
	SAY(destroy_vm(other, 0));
	SAY(destroy_vm(other, 0));
	SAY(destroy_vm(vm, 0));
}

static void wrong_requests(long vm, long b)
{
	struct map flags = {.vm = (uint32_t)vm, .flags = 1, .at = GENERAL, .buffer = (uint32_t)b, .size = PAGE};
	struct map pad = {.vm = (uint32_t)vm, .at = GENERAL, .buffer = (uint32_t)b, .pad = 1, .size = PAGE};
	struct map odd = {.vm = (uint32_t)vm, .at = GENERAL + 1, .buffer = (uint32_t)b, .size = PAGE};
	struct map bit = {.vm = (uint32_t)vm, .at = GENERAL, .buffer = (uint32_t)b, .size = 100};
	struct map inside = {.vm = (uint32_t)vm, .at = GENERAL, .buffer = (uint32_t)b, .offset = 8, .size = PAGE};
	struct map wraps = {.vm = (uint32_t)vm, .at = GENERAL, .buffer = (uint32_t)b, .offset = ~0ull - 4095, .size = 2 * PAGE};
	struct unmap unpad = {(uint32_t)vm, 1, GENERAL, PAGE};
	printf("# wrong requests\n");
	SAY(ask(_IOW('d', 0x45, struct map), &flags));
	SAY(ask(_IOW('d', 0x45, struct map), &pad));
	SAY(ask(_IOW('d', 0x45, struct map), &odd));
	SAY(ask(_IOW('d', 0x45, struct map), &bit));
	SAY(ask(_IOW('d', 0x45, struct map), &inside));
	SAY(ask(_IOW('d', 0x45, struct map), &wraps));
	SAY(ask(_IOW('d', 0x46, struct unmap), &unpad));
	SAY(map(0, GENERAL, b, 0, 1));
	SAY(map(12345, GENERAL, b, 0, 1));
	SAY(map(vm, GENERAL, 0, 0, 1));
	SAY(map(vm, GENERAL, 12345, 0, 1));
	SAY(map(vm, GENERAL, b, 0, 0));
	SAY(map(vm, GENERAL, b, 0, 17));
	SAY(map(vm, GENERAL, b, 16, 1));
	SAY(map(vm, GENERAL, b, 15, 2));
	SAY(unmap(12345, GENERAL, 1));
	SAY(unmap(vm, GENERAL, 1));
	SAY(unmap(vm, GENERAL, 0));
	SAY(unmap(vm, 1, 1));
}

static void heaps(long vm, long b)
{
	printf("# heaps\n");
	SAY(map(vm, 0, b, 0, 1));
	SAY(map(vm, GENERAL - PAGE, b, 0, 1));
	SAY(map(vm, GENERAL - PAGE, b, 0, 2));
	SAY(map(vm, GENERAL, b, 0, 1));
	SAY(map(vm, GENERAL_END - PAGE, b, 0, 1));
	SAY(map(vm, GENERAL_END - PAGE, b, 0, 2));
	SAY(map(vm, GENERAL_END, b, 0, 1));
	SAY(map(vm, PDS, b, 0, 1));
	SAY(map(vm, USC, b, 0, 1));
	SAY(map(vm, REGION_HEADERS, b, 0, 1));
	SAY(map(vm, 1ull << 40, b, 0, 1));
	SAY(map(vm, ~0ull - 4095, b, 0, 1));
	SAY(unmap(vm, GENERAL, 1));
	SAY(unmap(vm, GENERAL_END - PAGE, 1));
	SAY(unmap(vm, PDS, 1));
	SAY(unmap(vm, USC, 1));
}

static void overlaps(long vm, long b, long c)
{
	printf("# overlaps\n");
	SAY(map(vm, GENERAL, b, 0, 10));
	SAY(map(vm, GENERAL + 4 * PAGE, c, 3, 2));
	SAY(unmap(vm, GENERAL, 10));
	SAY(unmap(vm, GENERAL, 3));
	SAY(unmap(vm, GENERAL + PAGE, 1));
	SAY(unmap(vm, GENERAL + 4 * PAGE, 2));
	SAY(unmap(vm, GENERAL + 4 * PAGE, 2));
	SAY(unmap(vm, GENERAL, 4));
	SAY(unmap(vm, GENERAL + 6 * PAGE, 4));
	SAY(map(vm, GENERAL, b, 0, 4));
	SAY(map(vm, GENERAL + 4 * PAGE, b, 4, 4));
	SAY(map(vm, GENERAL + 2 * PAGE, c, 0, 4));
	SAY(unmap(vm, GENERAL, 2));
	SAY(unmap(vm, GENERAL + 6 * PAGE, 2));
	SAY(map(vm, GENERAL + 2 * PAGE, c, 0, 4)); /* the same again */
	SAY(unmap(vm, GENERAL + 2 * PAGE, 4));
	SAY(map(vm, GENERAL + 0x1ff000, b, 0, 16)); /* over a table's end */
	SAY(unmap(vm, GENERAL + 0x1ff000, 16));
	SAY(map(vm, GENERAL + (1ull << 30) - PAGE, b, 0, 16)); /* and a directory's */
	SAY(unmap(vm, GENERAL + (1ull << 30) - PAGE, 16));
}

static void lives(void)
{
	long vm = make_vm(0), other = make_vm(0), b = make_bo(16, BYPASS | CPU), p = make_bo(4, PROTECT);
	printf("# lives\n");
	SAY(map(vm, GENERAL, b, 0, 16));
	SAY(map(vm, GENERAL + 16 * PAGE, b, 0, 16)); /* twice in one space */
	SAY(map(other, GENERAL, b, 0, 16));
	SAY(map(vm, PDS, p, 0, 4));
	SAY(close_bo(b)); /* while it is mapped */
	SAY(map(vm, GENERAL + 64 * PAGE, b, 0, 1));
	SAY(unmap(vm, GENERAL, 16));
	SAY(destroy_vm(vm, 0)); /* with mappings left */
	SAY(unmap(vm, GENERAL + 16 * PAGE, 16));
	SAY(unmap(other, GENERAL, 16));
	SAY(close_bo(p));
	/* `other` is left to the end of the program. */
}

/* ── stress ─────────────────────────────────────────────────────────────── */

static long shared, rounds;

static void *worker(void *arg)
{
	uint32_t rng = (uint32_t)(uintptr_t)arg;
	long bad = 0;
	for (long i = 0; i < rounds; i++) {
		rng = rng * 1664525u + 1013904223u;
		uint64_t pages = 1 + (rng >> 8) % 64, at = GENERAL + ((rng >> 16) % 4096) * PAGE;
		long b = make_bo(pages, 0);
		bad += b <= 0 || map(shared, at, b, 0, pages) != 0;
		if (rng >> 31) {
			long rc = unmap(shared, at, pages); /* another thread may have cut it */
			bad += rc != 0 && rc != -ENOENT;
		}
		bad += close_bo(b) != 0;
	}
	return (void *)bad;
}

/* Four threads in one space; `kill` ends them in the middle of it. */
static long one_process(int kill)
{
	pthread_t t[4];
	long bad = 0;
	void *each;
	shared = make_vm(0);
	for (uintptr_t i = 0; i < 4; i++) {
		pthread_create(&t[i], NULL, worker, (void *)(i + 1));
	}
	if (kill) {
		usleep(20000);
		_exit(0);
	}
	for (int i = 0; i < 4; i++) {
		pthread_join(t[i], &each);
		bad += (long)each;
	}
	return bad;
}

static long free_kb(const char *name)
{
	char line[128];
	long kb = -1;
	FILE *f = fopen("/proc/meminfo", "r");
	while (f != NULL && fgets(line, sizeof line, f) != NULL) {
		kb = strncmp(line, name, strlen(name)) == 0 ? atol(line + strlen(name)) : kb;
	}
	fclose(f);
	return kb;
}

static int stress(void)
{
	int status, bad = 0;
	long before = free_kb("Areas:");
	for (int i = 0; i < 12; i++) {
		pid_t child = fork();
		if (child == 0) {
			gpu = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
			_exit(one_process(i % 3 == 2) != 0);
		}
		waitpid(child, &status, 0);
		bad += status != 0;
	}
	printf("stress: %d of 12 went wrong; areas %ld kB before, %ld after\n", bad, before, free_kb("Areas:"));
	return bad != 0 || free_kb("Areas:") != before;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	gpu = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
	if (gpu < 0 || make_vm(0) < 0) {
		printf("there is no GPU here: %s\n", strerror(errno));
		return 1;
	}
	if (argc == 3 && strcmp(argv[1], "stress") == 0) {
		rounds = atol(argv[2]);
		return stress();
	}
	long vm = make_vm(0), b = make_bo(16, CPU), c = make_bo(16, 0);
	spaces();
	wrong_requests(vm, b);
	heaps(vm, b);
	overlaps(vm, b, c);
	lives();
	return 0;
}
