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

/* Linux 6.3's, which the C library may not name yet. */
#ifndef MFD_NOEXEC_SEAL
#define MFD_NOEXEC_SEAL 0x0008U
#endif
#ifndef MFD_EXEC
#define MFD_EXEC 0x0010U
#endif
#ifndef F_SEAL_EXEC
#define F_SEAL_EXEC 0x0020
#endif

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

/* The same mapping grown again and again, as a Wayland client's cursor pool
 * is (four sizes in a row): each time all of it, as one mapping. A kernel
 * that recorded the first growth as a mapping of its own refused the second
 * (2026-12-24: Alpine's GTK could not open the display). */
static void check_remap_again(void)
{
	static const size_t pages[] = {2, 3, 7, 16};
	int fd = memfd_create("regrown", 0);
	size_t had = 1;
	char *a;

	ftruncate(fd, PAGE);
	a = map(fd, PAGE, 0);
	a[1] = 'a';
	for (size_t i = 0; i < sizeof pages / sizeof pages[0] && a != MAP_FAILED; i++) {
		ftruncate(fd, pages[i] * PAGE);
		a = mremap(a, had * PAGE, pages[i] * PAGE, MREMAP_MAYMOVE);
		check_that("remap-grows-again", a != MAP_FAILED, a == MAP_FAILED ? -errno : (long)pages[i]);
		if (a != MAP_FAILED) {
			a[pages[i] * PAGE - 1] = (char)('0' + i);
			had = pages[i];
		}
	}
	check_rc("regrown-keeps-all", a != MAP_FAILED && a[1] == 'a' && a[2 * PAGE - 1] == '0' && a[7 * PAGE - 1] == '2', 1);
	if (a != MAP_FAILED) {
		munmap(a, had * PAGE);
	}
	close(fd);
}

/* mremap of a shared mapping, as libwayland's server grows a client's shm
 * pool: the file grown first, then its mapping, which keeps what it held and
 * writes through to the file at its new size. */
static void check_remap(void)
{
	int fd = memfd_create("remapped", 0);
	char *a, *b, byte = 0;

	ftruncate(fd, PAGE);
	a = map(fd, PAGE, 0);
	a[7] = 'r';
	ftruncate(fd, 3 * PAGE);
	b = mremap(a, PAGE, 3 * PAGE, MREMAP_MAYMOVE);
	check_that("remap-grows", b != MAP_FAILED, b == MAP_FAILED ? -errno : 0);
	if (b == MAP_FAILED) {
		return;
	}
	check_rc("keeps-what-it-held", b[7], 'r');
	b[2 * PAGE + 3] = 'g';
	check_rc("writes-through-at-the-new-size", pread(fd, &byte, 1, 2 * PAGE + 3) == 1 && byte == 'g', 1);
	b = mremap(b, 3 * PAGE, PAGE, 0);
	check_rc("shrinks-in-place", b != MAP_FAILED && b[7] == 'r', 1);
	munmap(b, PAGE);
	close(fd);
	check_remap_again();
}

/* A memfd opened again through /proc/self/fd, read-only: what a program
 * hands to another that must not write (Firefox freezes its shared memory
 * so). The second description reads the same memory and refuses every way
 * of writing it. */
static void check_reopen(void)
{
	int fd = memfd_create("reopened", MFD_ALLOW_SEALING);
	char path[64], byte = 0, *view;
	int ro, rw;

	puts("# opened again through /proc/self/fd");
	ftruncate(fd, PAGE);
	pwrite(fd, "abc", 3, 0);
	snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
	ro = open(path, O_RDONLY | O_CLOEXEC);
	check_that("reopen-read-only", ro >= 0, ro < 0 ? -errno : 0);
	if (ro < 0) {
		close(fd);
		return;
	}
	check_rc("reads-the-same", pread(ro, &byte, 1, 1) == 1 && byte == 'b', 1);
	check_rc("write-refused", result(write(ro, "x", 1)), -EBADF);
	check_rc("truncate-refused", result(ftruncate(ro, 2 * PAGE)), -EINVAL);
	check_rc("seal-refused", result(fcntl(ro, F_ADD_SEALS, F_SEAL_SHRINK)), -EPERM);
	check_rc("writable-map-refused", mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, ro, 0) == MAP_FAILED ? -errno : 0,
		 -EACCES);
	view = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, ro, 0);
	check_that("read-map", view != MAP_FAILED, view == MAP_FAILED ? -errno : 0);
	pwrite(fd, "Z", 1, 5);
	check_rc("sees-the-writer", view != MAP_FAILED && view[5] == 'Z', 1);
	check_rc("mprotect-write-refused", view == MAP_FAILED ? 0 : result(mprotect(view, PAGE, PROT_READ | PROT_WRITE)),
		 -EACCES);
	rw = open(path, O_RDWR);
	check_that("reopen-writable", rw >= 0, rw < 0 ? -errno : 0);
	check_rc("no-such-descriptor", result(open("/proc/self/fd/987", O_RDONLY)), -ENOENT);
	check_rc("not-a-number", result(open("/proc/self/fd/-1", O_RDONLY)), -ENOENT);
	check_rc("a-number-too-long", result(open("/proc/self/fd/99999999999999999999", O_RDONLY)), -ENOENT);
	close(fd);
	close(rw);
	check_rc("outlives-the-first", pread(ro, &byte, 1, 5) == 1 && byte == 'Z', 1);
	munmap(view, PAGE);
	close(ro);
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

/* Seals (Wayland clients seal their buffers' size): the same on both, but for
 * the write seal, which minikern refuses (EINVAL) and Linux keeps. */
static void check_seals(void)
{
	int fd = memfd_create("sealed", MFD_ALLOW_SEALING), plain = memfd_create("plain", 0);
	int noexec = memfd_create("noexec", MFD_NOEXEC_SEAL), write_seal;

	check_rc("plain-is-sealed-shut", fcntl(plain, F_GET_SEALS), F_SEAL_SEAL);
	check_rc("plain-takes-none", fcntl(plain, F_ADD_SEALS, F_SEAL_SHRINK), -EPERM);
	check_rc("sealing-starts-empty", fcntl(fd, F_GET_SEALS), 0);
	check_rc("grows-unsealed", result(ftruncate(fd, 2 * PAGE)), 0);
	check_rc("seal-size", fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW), 0);
	check_rc("no-shrink", result(ftruncate(fd, PAGE)), -EPERM);
	check_rc("no-grow", result(ftruncate(fd, 3 * PAGE)), -EPERM);
	check_rc("no-write-past-the-end", result(pwrite(fd, "x", 1, 2 * PAGE)), -EPERM);
	check_rc("writes-inside", result(pwrite(fd, "x", 1, PAGE)), 1);
	check_rc("same-size-is-fine", result(ftruncate(fd, 2 * PAGE)), 0);
	check_rc("unknown-seal", fcntl(fd, F_ADD_SEALS, 0x4000), -EINVAL);
	write_seal = fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE);
	check_that("write-seal-kept-or-refused", write_seal == 0 ? result(pwrite(fd, "y", 1, 0)) == -EPERM
								 : errno == EINVAL, write_seal);
	check_rc("seal-the-seals", fcntl(fd, F_ADD_SEALS, F_SEAL_SEAL), 0);
	check_rc("then-no-more", fcntl(fd, F_ADD_SEALS, F_SEAL_EXEC), -EPERM);
	check_rc("not-a-memfd", fcntl(0, F_GET_SEALS), -EINVAL);
	check_that("noexec-seal", (fcntl(noexec, F_GET_SEALS) & F_SEAL_EXEC) != 0, fcntl(noexec, F_GET_SEALS));
	check_rc("noexec-and-exec", memfd_create("x", MFD_NOEXEC_SEAL | MFD_EXEC), -EINVAL);
	close(fd), close(plain), close(noexec);
}

/* posix_fallocate: Wayland clients make their buffers with it. It grows the
 * file, leaves a larger one alone, and honours the grow seal. */
static void check_fallocate(void)
{
	int fd = memfd_create("fallocate", MFD_ALLOW_SEALING);
	struct stat st;

	check_rc("fallocate-grows", posix_fallocate(fd, 0, 3 * PAGE), 0);
	check_rc("to-there", fstat(fd, &st) == 0 ? st.st_size : -errno, 3 * PAGE);
	check_rc("inside-changes-nothing", posix_fallocate(fd, PAGE, 10), 0);
	check_rc("still-there", fstat(fd, &st) == 0 ? st.st_size : -errno, 3 * PAGE);
	check_rc("wraps", posix_fallocate(fd, 0x7fffffffffffff00LL, 0x1000), EFBIG);
	check_rc("zero-length", posix_fallocate(fd, 0, 0), EINVAL);
	fcntl(fd, F_ADD_SEALS, F_SEAL_GROW);
	check_rc("not-past-the-grow-seal", posix_fallocate(fd, 0, 4 * PAGE), EPERM);
	check_rc("but-inside-it", posix_fallocate(fd, 0, 2 * PAGE), 0);
	close(fd);
}

int main(void)
{
	check_start();
	check_making();
	check_bytes();
	check_size();
	check_mapping();
	check_seals();
	check_fallocate();
	check_remap();
	check_reopen();
	check_leaks();
	return check_result("memfd");
}
