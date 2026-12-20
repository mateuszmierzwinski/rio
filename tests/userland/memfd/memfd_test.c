// SPDX-License-Identifier: MIT
//
// memfd_create (plan D5.2): a file without a path, read, written, sized and
// mapped shared. Where minikern gives less than Linux (kernel/src/kernel/memfd.h)
// it is not checked here: every answer must be the same on both.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define PAGE 4096L

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

static char *map(int fd, long bytes, long at)
{
	return mmap(NULL, (size_t)bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, at);
}

static void check_making(void)
{
	char name[251];
	int fd = memfd_create("plain", 0), closing = memfd_create("", MFD_CLOEXEC);
	struct stat st = {0};
	printf("# making one\n");
	memset(name, 'n', sizeof name);
	name[250] = '\0';
	check_that("made", fd >= 0, result(fd));
	check_rc("stays-over-exec", fcntl(fd, F_GETFD), 0);
	check_rc("or-does-not", fcntl(closing, F_GETFD), FD_CLOEXEC);
	check_rc("unknown-flag", memfd_create("x", 0x4000), -EINVAL);
	check_rc("bad-address", memfd_create((const char *)8, 0), -EFAULT);
	check_rc("name-too-long", memfd_create(name, 0), -EINVAL);
	name[249] = '\0';
	int longest = memfd_create(name, 0);
	check_that("longest-name", longest >= 0, result(longest));
	check_rc("is-a-regular-file", fstat(fd, &st) == 0 && S_ISREG(st.st_mode), 1);
	check_rc("empty", st.st_size, 0);
	close(longest);
	close(closing);
	close(fd);
}

static void check_bytes(void)
{
	char in[3 * PAGE], out[3 * PAGE];
	struct stat st = {0};
	int fd = memfd_create("bytes", 0);
	printf("# reading and writing\n");
	for (long i = 0; i < 3 * PAGE; i++) {
		in[i] = (char)(i * 7 + i / PAGE);
	}
	check_rc("writes", result(write(fd, in, 2 * PAGE + 100)), 2 * PAGE + 100);
	check_rc("grew", fstat(fd, &st) == 0 ? st.st_size : -errno, 2 * PAGE + 100);
	check_rc("at-the-end", result(read(fd, out, 10)), 0);
	check_rc("rewinds", lseek(fd, 0, SEEK_SET), 0);
	check_rc("reads-to-the-end", result(read(fd, out, sizeof out)), 2 * PAGE + 100);
	check_rc("the-same", memcmp(in, out, 2 * PAGE + 100), 0);
	check_rc("over-a-page-edge", result(pread(fd, out, 200, PAGE - 100)), 200);
	check_rc("the-same-there", memcmp(in + PAGE - 100, out, 200), 0);
	check_rc("past-the-end", result(pread(fd, out, 10, 9 * PAGE)), 0);
	check_rc("writes-far-out", result(pwrite(fd, "far", 3, 5 * PAGE)), 3);
	check_rc("the-gap-is-zero", pread(fd, out, 1, 4 * PAGE) == 1 && out[0] == 0, 1);
	check_rc("end", lseek(fd, 0, SEEK_END), 5 * PAGE + 3);
	check_rc("bad-address", result(pread(fd, (void *)8, 10, 0)), -EFAULT);
	close(fd);
}

static void check_size(void)
{
	int fd = memfd_create("size", 0);
	char byte = 1;
	printf("# its size\n");
	check_rc("grows", result(ftruncate(fd, 4 * PAGE)), 0);
	check_rc("to-that", lseek(fd, 0, SEEK_END), 4 * PAGE);
	check_rc("starts-as-zero", pread(fd, &byte, 1, 4 * PAGE - 1) == 1 && byte == 0, 1);
	pwrite(fd, "abcdef", 6, PAGE);
	check_rc("shrinks", result(ftruncate(fd, PAGE + 3)), 0);
	check_rc("grows-again", result(ftruncate(fd, 2 * PAGE)), 0);
	check_rc("what-was-kept", pread(fd, &byte, 1, PAGE + 2) == 1 && byte == 'c', 1);
	check_rc("what-was-cut", pread(fd, &byte, 1, PAGE + 3) == 1 && byte == 0, 1);
	check_rc("negative", result(ftruncate(fd, -1)), -EINVAL);
	close(fd);
}

static void check_mapping(void)
{
	int fd = memfd_create("mapped", 0), status = -1;
	ftruncate(fd, 4 * PAGE);
	char *a = map(fd, 4 * PAGE, 0), *b = map(fd, PAGE, 2 * PAGE), byte = 0;
	printf("# mapped\n");
	check_rc("maps-twice", a != MAP_FAILED && b != MAP_FAILED, 1);
	if (a == MAP_FAILED || b == MAP_FAILED) {
		return;
	}
	a[2 * PAGE + 9] = 'm';
	check_rc("the-other-sees-it", b[9], 'm');
	check_rc("so-does-read", pread(fd, &byte, 1, 2 * PAGE + 9) == 1 && byte == 'm', 1);
	pwrite(fd, "w", 1, 2 * PAGE + 10);
	check_rc("and-it-sees-write", b[10], 'w');
	if (fork() == 0) {
		a[5] = 'c';
		_exit(0);
	}
	wait(&status);
	check_rc("shared-with-a-child", status == 0 && a[5] == 'c', 1);
	close(fd);
	check_rc("stays-after-close", a[5] == 'c' && b[9] == 'm', 1);
	char *placed = mmap(a, PAGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
	check_rc("replaced-in-part", placed == a && b[9] == 'm', 1);
	munmap(a, 4 * PAGE);
	munmap(b, PAGE);
}

static long free_kb(void)
{
	char line[128];
	long kb = -1;
	FILE *f = fopen("/proc/meminfo", "r");
	while (f != NULL && fgets(line, sizeof line, f) != NULL && sscanf(line, "MemFree: %ld", &kb) != 1) {
	}
	fclose(f);
	return kb;
}

/* 8 MiB a round: a tenth of one lost round in all is more than noise. */
static void check_leaks(void)
{
	long before = 0;
	printf("# nothing is left\n");
	for (int round = 0; round < 41; round++) {
		int fd = memfd_create("leak", 0);
		ftruncate(fd, 8 << 20);
		char *p = map(fd, 8 << 20, 0);
		for (long i = 0; p != MAP_FAILED && i < 8 << 20; i += PAGE) {
			p[i] = 1;
		}
		munmap(p, 4 << 20);
		ftruncate(fd, round % 2 == 0 ? 0 : 1 << 20);
		close(fd);
		munmap(p + (4 << 20), 4 << 20);
		before = round == 0 ? free_kb() : before;
	}
	check_that("memory", before - free_kb() < 40 * 8192 / 10, before - free_kb());
}

int main(void)
{
	check_start();
	check_making();
	check_bytes();
	check_size();
	check_mapping();
	check_leaks();
	return check_result("memfd");
}
