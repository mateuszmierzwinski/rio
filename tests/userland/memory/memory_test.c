// SPDX-License-Identifier: MIT
//
// B2.4: the memory contract a libc, its allocator and its dynamic loader
// rely on: what mmap gives and refuses, what a file mapping shows, what
// protection means (tried, with the fault caught), and what madvise, mremap
// and brk do to the bytes.
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define PAGE 4096L
#define COW_ROUNDS 50L
#define RW (PROT_READ | PROT_WRITE)
#define ANON (MAP_PRIVATE | MAP_ANONYMOUS)

static sigjmp_buf back;

static void on_fault(int signo)
{
	siglongjmp(back, signo);
}

/* faults is the signal a read (or write) at p raises, 0 for none. */
static int faults(volatile char *p, int write)
{
	int signo = sigsetjmp(back, 1);
	if (signo == 0) {
		char c = *p;
		if (write) {
			*p = c;
		}
	}
	return signo;
}

static int all(const char *p, size_t n, char want)
{
	for (size_t i = 0; i < n; i++) {
		if (p[i] != want) {
			return 0;
		}
	}
	return 1;
}

static long rc_of(const void *p)
{
	return p == MAP_FAILED ? -errno : 0;
}

static void check_anonymous(void)
{
	char *p = mmap(NULL, 8 * PAGE, RW, ANON, -1, 0);
	check_that("anonymous-is-zero", rc_of(p) == 0 && all(p, 8 * PAGE, 0), rc_of(p));
	check_that("page-aligned", ((uintptr_t)p & (PAGE - 1)) == 0, 0);
	memset(p, 7, 8 * PAGE);
	check_rc("unmap-the-middle", munmap(p + 2 * PAGE, 2 * PAGE), 0);
	check_that("middle-is-gone", faults(p + 2 * PAGE, 0) == SIGSEGV && faults(p + 4 * PAGE - 1, 0) == SIGSEGV, 0);
	check_that("sides-are-kept", all(p, 2 * PAGE, 7) && all(p + 4 * PAGE, 4 * PAGE, 7), 0);
	char *q = mmap(p + 2 * PAGE, 2 * PAGE, RW, ANON | MAP_FIXED, -1, 0);
	check_that("fixed-fills-the-hole", q == p + 2 * PAGE && all(q, 2 * PAGE, 0), rc_of(q));
	q = mmap(p, PAGE, RW, ANON | MAP_FIXED, -1, 0);
	check_that("fixed-replaces-what-was-there", q == p && all(q, PAGE, 0) && p[PAGE] == 7, rc_of(q));
	q = mmap(p, PAGE, RW, ANON | MAP_FIXED_NOREPLACE, -1, 0);
	check_that("noreplace-refuses", rc_of(q) == -EEXIST, rc_of(q));
	q = mmap(p, PAGE, RW, ANON, -1, 0);
	check_that("a-hint-never-replaces", q != p && rc_of(q) == 0, rc_of(q));
	munmap(q, PAGE);
	q = mmap((void *)0x30000000, PAGE, RW, ANON, -1, 0);
	check_that("a-free-hint-is-taken", q == (char *)0x30000000, (long)q);
	munmap(q, PAGE);
	check_rc("unmap-all", munmap(p, 8 * PAGE), 0);
	check_rc("unmap-nothing-is-fine", munmap(p, 8 * PAGE), 0);
}

static void check_refusals(void)
{
	void *p = mmap(NULL, 0, RW, ANON, -1, 0);
	check_that("mmap-zero-length", rc_of(p) == -EINVAL, rc_of(p));
	p = (void *)syscall(SYS_mmap, NULL, PAGE, RW, MAP_ANONYMOUS, -1, 0);
	check_that("mmap-neither-shared-nor-private", rc_of(p) == -EINVAL, rc_of(p));
	p = mmap((void *)0x10001, PAGE, RW, ANON | MAP_FIXED, -1, 0);
	check_that("mmap-fixed-misaligned", rc_of(p) == -EINVAL, rc_of(p));
	p = mmap(NULL, PAGE, RW, MAP_PRIVATE, 999, 0);
	check_that("mmap-bad-descriptor", rc_of(p) == -EBADF, rc_of(p));
	p = mmap(NULL, (size_t)1 << 62, RW, ANON, -1, 0);
	check_that("mmap-absurd-length", rc_of(p) == -ENOMEM, rc_of(p));
	check_rc("munmap-misaligned", munmap((void *)0x10001, PAGE), -EINVAL);
	check_rc("munmap-zero-length", munmap((void *)0x10000, 0), -EINVAL);
	/* The call itself: musl's mprotect() rounds the address down first. */
	check_rc("mprotect-misaligned", syscall(SYS_mprotect, 0x10001, PAGE, PROT_READ), -EINVAL);
	char *q = mmap(NULL, PAGE, RW, ANON, -1, 0);
	munmap(q, PAGE);
	check_rc("mprotect-unmapped", mprotect(q, PAGE, PROT_READ), -ENOMEM);
}

static void check_protection(void)
{
	char *p = mmap(NULL, 4 * PAGE, RW, ANON, -1, 0);
	memset(p, 5, 4 * PAGE);
	check_rc("mprotect-read-only", mprotect(p + PAGE, PAGE, PROT_READ), 0);
	check_that("read-only-reads-not-writes", faults(p + PAGE, 0) == 0 && faults(p + PAGE, 1) == SIGSEGV, 0);
	check_that("neighbours-still-write", faults(p, 1) == 0 && faults(p + 2 * PAGE, 1) == 0, 0);
	check_rc("mprotect-none", mprotect(p + 2 * PAGE, PAGE, PROT_NONE), 0);
	check_that("none-does-not-read", faults(p + 2 * PAGE, 0) == SIGSEGV, 0);
	check_rc("mprotect-back", mprotect(p, 4 * PAGE, RW), 0);
	check_that("bytes-survive-protection", all(p, 4 * PAGE, 5) && faults(p + 2 * PAGE, 1) == 0, 0);
	munmap(p, 4 * PAGE);
	char *guard = mmap(NULL, 16 * PAGE, PROT_NONE, ANON | MAP_NORESERVE, -1, 0);
	check_rc("commit-inside-a-reservation", mprotect(guard + PAGE, 2 * PAGE, RW), 0);
	guard[PAGE] = 1;
	check_that("reservation-edges-fault", faults(guard, 0) == SIGSEGV && faults(guard + 3 * PAGE, 0) == SIGSEGV, 0);
	munmap(guard, 16 * PAGE);
}

/* Code written, made executable, and run: what a JIT and a loader's
 * relocated text need, instruction cache included. */
static void check_execute(void)
{
	uint32_t code[] = {0x02a00513, 0x00008067}; /* li a0, 42; ret */
	uint32_t *p = mmap(NULL, PAGE, RW, ANON, -1, 0);
	memcpy(p, code, sizeof code);
	mprotect(p, PAGE, PROT_READ | PROT_EXEC);
	__builtin___clear_cache((char *)p, (char *)p + sizeof code);
	check_that("generated-code-runs", ((int (*)(void))p)() == 42, 0);
	munmap(p, PAGE);
	p = mmap(NULL, PAGE, RW, ANON, -1, 0);
	memcpy(p, code, sizeof code);
	int signo = sigsetjmp(back, 1);
	if (signo == 0) {
		((int (*)(void))p)();
	}
	check_that("data-does-not-run", signo == SIGSEGV, signo);
	munmap(p, PAGE);
}

/* A file of two and a half pages: page i holds 'a' + i. */
static int make_file(const char *path)
{
	char page[PAGE];
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
	for (int i = 0; i < 3; i++) {
		memset(page, 'a' + i, sizeof page);
		write(fd, page, i < 2 ? PAGE : PAGE / 2);
	}
	return fd;
}

static void check_file(void)
{
	const char *path = "/tmp/memory-test";
	int fd;
	mkdir("/tmp", 0777);
	fd = make_file(path);
	char byte = 0, *p = mmap(NULL, 3 * PAGE, RW, MAP_PRIVATE, fd, 0);
	check_that("file-private-shows-the-file", rc_of(p) == 0 && p[0] == 'a' && p[PAGE] == 'b' && p[2 * PAGE] == 'c', rc_of(p));
	check_that("past-the-end-is-zero", all(p + 2 * PAGE + PAGE / 2, PAGE / 2, 0), p[3 * PAGE - 1]);
	p[0] = 'X';
	pread(fd, &byte, 1, 0);
	check_that("private-write-stays-private", byte == 'a' && p[0] == 'X', byte);
	munmap(p, 3 * PAGE);
	p = mmap(NULL, PAGE, PROT_READ, MAP_PRIVATE, fd, PAGE);
	check_that("file-offset", rc_of(p) == 0 && all(p, PAGE, 'b'), rc_of(p));
	close(fd);
	check_that("mapping-outlives-the-descriptor", p[10] == 'b', 0);
	munmap(p, PAGE);
	fd = open(path, O_RDONLY);
	p = mmap(NULL, PAGE, RW, MAP_PRIVATE, fd, 0);
	check_that("private-write-needs-only-read", rc_of(p) == 0, rc_of(p));
	p[1] = 'Y';
	munmap(p, PAGE);
	p = mmap(NULL, PAGE, PROT_READ, MAP_PRIVATE, fd, 100);
	check_that("file-offset-misaligned", rc_of(p) == -EINVAL, rc_of(p));
	/* As a loader does it: reserve by mapping the first segment, then lay
	 * the next over it at a fixed place, then zero-fill memory after it. */
	char *lib = mmap(NULL, 4 * PAGE, PROT_READ, MAP_PRIVATE, fd, 0);
	char *data = mmap(lib + 2 * PAGE, PAGE, RW, MAP_PRIVATE | MAP_FIXED, fd, PAGE);
	char *bss = mmap(lib + 3 * PAGE, PAGE, RW, ANON | MAP_FIXED, -1, 0);
	check_that("loader-layout", lib[0] == 'a' && data == lib + 2 * PAGE && all(data, PAGE, 'b') && all(bss, PAGE, 0), 0);
	data[5] = 'R';
	check_rc("loader-relro", mprotect(data, PAGE, PROT_READ), 0);
	check_that("relro-keeps-the-relocation", data[5] == 'R' && faults(data, 1) == SIGSEGV, 0);
	munmap(lib, 4 * PAGE);
	close(fd);
	unlink(path);
}

/* What a loader's rights changes must not do: give zeroes for a page of the
 * file it had not touched yet, or let it read what the file does not have. */
static void check_untouched_file(void)
{
	const char *path = "/tmp/memory-test2";
	int fd = make_file(path);
	char *p = mmap(NULL, 6 * PAGE, PROT_READ, MAP_PRIVATE, fd, 0);
	check_that("map-past-the-end", rc_of(p) == 0, rc_of(p));
	if (p == MAP_FAILED) {
		return;
	}
	check_that("touch-past-the-end-is-sigbus", faults(p + 3 * PAGE, 0) == SIGBUS, 0);
	mprotect(p + PAGE, PAGE, RW);
	check_that("untouched-file-page-keeps-the-file", all(p + PAGE, PAGE, 'b'), p[PAGE]);
	munmap(p, 6 * PAGE);
	close(fd);
	unlink(path);
}

/* A withheld page is still the process's: its child has it too. */
static void check_withheld_fork(void)
{
	int status = -1;
	char *p = mmap(NULL, PAGE, RW, ANON, -1, 0);
	memset(p, 6, PAGE);
	mprotect(p, PAGE, PROT_NONE);
	pid_t child = fork();
	if (child == 0) {
		int hidden = faults(p, 0) == SIGSEGV;
		mprotect(p, PAGE, RW);
		hidden = hidden && all(p, PAGE, 6);
		p[0] = 1;
		_exit(hidden ? 0 : 1);
	}
	waitpid(child, &status, 0);
	check_that("withheld-page-in-the-child", status == 0, status);
	mprotect(p, PAGE, RW);
	check_that("withheld-page-in-the-parent", all(p, PAGE, 6), p[0]);
	munmap(p, PAGE);
}

/* ends_with is the signal a child running body is killed by. */
static int ends_with(void (*body)(void))
{
	int status = 0;
	pid_t child = fork();
	if (child == 0) {
		signal(SIGSEGV, SIG_DFL);
		signal(SIGILL, SIG_DFL);
		body();
		_exit(0);
	}
	waitpid(child, &status, 0);
	return WIFSIGNALED(status) ? WTERMSIG(status) : 0;
}

static void touch_null(void)
{
	*(volatile char *)16 = 1;
}

static void run_nonsense(void)
{
	__asm__ volatile(".insn 0x0000000b");
}

static void check_deaths(void)
{
	check_rc("killed-by-sigsegv", ends_with(touch_null), SIGSEGV);
	check_rc("killed-by-sigill", ends_with(run_nonsense), SIGILL);
}

static void check_madvise(void)
{
	char *p = mmap(NULL, 4 * PAGE, RW, ANON, -1, 0);
	memset(p, 9, 4 * PAGE);
	check_rc("dontneed", madvise(p + PAGE, PAGE, MADV_DONTNEED), 0);
	check_that("dontneed-reads-zero", all(p + PAGE, PAGE, 0) && p[0] == 9 && p[2 * PAGE] == 9, 0);
	p[PAGE] = 3;
	check_that("dontneed-memory-is-usable", p[PAGE] == 3, 0);
	check_rc("madvise-misaligned", madvise(p + 1, PAGE, MADV_DONTNEED), -EINVAL);
	check_rc("madvise-unknown", madvise(p, PAGE, 9999), -EINVAL);
	check_rc("willneed-is-advice", madvise(p, PAGE, MADV_WILLNEED), 0);
	munmap(p, 4 * PAGE);
}

static void check_mremap(void)
{
	char *p = mmap(NULL, 4 * PAGE, RW, ANON, -1, 0), *q;
	memset(p, 4, 4 * PAGE);
	q = mremap(p, 4 * PAGE, 2 * PAGE, 0);
	check_that("shrink-in-place", q == p && all(p, 2 * PAGE, 4) && faults(p + 2 * PAGE, 0) == SIGSEGV, rc_of(q));
	mmap(p + 2 * PAGE, PAGE, RW, ANON | MAP_FIXED, -1, 0);
	q = mremap(p, 2 * PAGE, 4 * PAGE, 0);
	check_that("grow-blocked-without-maymove", rc_of(q) == -ENOMEM, rc_of(q));
	q = mremap(p, 2 * PAGE, 300 * PAGE, MREMAP_MAYMOVE);
	check_that("grow-moves-the-bytes", rc_of(q) == 0 && all(q, 2 * PAGE, 4) && all(q + 2 * PAGE, 298 * PAGE, 0), rc_of(q));
	check_that("the-old-place-is-gone", q == p || faults(p, 0) == SIGSEGV, 0);
	munmap(q, 300 * PAGE);
	munmap(p + 2 * PAGE, PAGE);
	q = mremap(p, PAGE, 0, MREMAP_MAYMOVE);
	check_that("mremap-to-nothing", rc_of(q) == -EINVAL, rc_of(q));
}

/* Uses n KiB of stack, touching every page. */
static __attribute__((noinline)) long deep(int kib)
{
	volatile char here[1024];
	here[0] = (char)kib;
	here[1023] = 1;
	return kib <= 0 ? here[1023] : deep(kib - 1) + here[1023];
}

static void check_stack(void)
{
	check_that("stack-of-several-megabytes", deep(5000) == 5001, 0);
}

static void check_brk(void)
{
	char *end = (char *)syscall(SYS_brk, 0);
	check_that("brk-grows", (char *)syscall(SYS_brk, end + 3 * PAGE) == end + 3 * PAGE, 0);
	check_that("brk-memory-is-zero", all(end, 3 * PAGE, 0), 0);
	memset(end, 1, 3 * PAGE);
	check_that("brk-shrinks", (char *)syscall(SYS_brk, end) == end, 0);
	syscall(SYS_brk, end + PAGE);
	check_that("brk-again-is-zero-again", all(end + 16, PAGE - 16, 0), 0);
	int status = -1;
	end[20] = 'h';
	pid_t child = fork();
	if (child == 0) {
		_exit(end[20] != 'h');
	}
	waitpid(child, &status, 0);
	check_that("fork-with-a-heap-on-the-break", status == 0, status);
	check_that("brk-refusal-keeps-the-break", (char *)syscall(SYS_brk, (void *)16) == end + PAGE, 0);
	syscall(SYS_brk, end);
	char *wall = (char *)(((uintptr_t)end + 5 * PAGE) & ~(uintptr_t)(PAGE - 1));
	if (mmap(wall, PAGE, RW, ANON | MAP_FIXED, -1, 0) == wall) {
		wall[0] = 'w';
		check_that("brk-stops-at-a-mapping", (char *)syscall(SYS_brk, end + 20 * PAGE) == end && wall[0] == 'w', 0);
		munmap(wall, PAGE);
	}
}

static void check_fork(void)
{
	char *p = mmap(NULL, 2 * PAGE, RW, ANON, -1, 0);
	char *s = mmap(NULL, PAGE, RW, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	int status = 0;
	p[0] = 'p';
	pid_t child = fork();
	if (child == 0) {
		int saw = p[0] == 'p';
		p[0] = 'c';
		if (s != MAP_FAILED) {
			s[0] = 'c';
		}
		_exit(saw ? 0 : 1);
	}
	waitpid(child, &status, 0);
	check_that("child-saw-the-parents-bytes", status == 0, status);
	check_that("private-after-fork", p[0] == 'p', p[0]);
	check_that("shared-after-fork", s != MAP_FAILED && s[0] == 'c', rc_of(s));
}

/* What an allocator does all day, checked: sizes that cross the mmap
 * threshold, realloc growth, and every byte still its owner's. */
/* What two threads on two CPUs pass between them, on a page `fork` shares. */
struct relay {
	atomic_int turn;
	atomic_int leave; /* the children may go */
	volatile long *page;
	int stale;
};

static void on_cpu(int cpu)
{
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	sched_setaffinity(0, sizeof set, &set);
}

/* Waits without a system call: one could hide what this is looking for. */
static void until(struct relay *r, int turn)
{
	while (atomic_load(&r->turn) != turn) {
	}
}

/* Reads the page before the writer's copy is made, and after. */
static void *second_reader(void *arg)
{
	struct relay *r = arg;
	on_cpu(1);
	for (long round = 1; round <= COW_ROUNDS; round++) {
		until(r, 1);
		r->stale += r->page[0] != round;
		atomic_store(&r->turn, 2);
		until(r, 3);
		r->stale += r->page[0] != -round;
		atomic_store(&r->turn, 0);
	}
	return NULL;
}

/* After `fork`, the first write gives the writer's process another frame.
 * Its other threads must see that one at once: with the old translation left
 * on their CPUs they went on reading the child's frame (libc-test's
 * raise-race lost counts by it, one run in hundreds). */
static void check_fork_with_threads(void)
{
	struct relay *r = mmap(NULL, PAGE, RW, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	pthread_t reader;
	r->page = mmap(NULL, PAGE, RW, ANON, -1, 0);
	on_cpu(0);
	pthread_create(&reader, NULL, second_reader, r);
	for (long round = 1; round <= COW_ROUNDS; round++) {
		pid_t child;
		r->page[0] = round;
		atomic_store(&r->leave, 0);
		child = fork();
		if (child == 0) {
			while (atomic_load(&r->leave) == 0) {
				usleep(100);
			}
			_exit(r->page[0] == round ? 0 : 1);
		}
		atomic_store(&r->turn, 1);
		until(r, 2);
		r->page[0] = -round; /* copied here: the child still holds the old frame */
		atomic_store(&r->turn, 3);
		until(r, 0);
		atomic_store(&r->leave, 1);
		int status = 0;
		waitpid(child, &status, 0);
		r->stale += status != 0;
	}
	pthread_join(reader, NULL);
	check_rc("fork-copy-seen-by-every-thread", r->stale, 0);
}

static void check_malloc(void)
{
	enum { SLOTS = 64, ROUNDS = 4000 };
	static char *slot[SLOTS];
	static size_t size[SLOTS];
	unsigned seed = 1;
	int bad = 0;
	for (int r = 0; r < ROUNDS; r++) {
		seed = seed * 1103515245u + 12345u;
		int i = (seed >> 16) % SLOTS;
		size_t n = 1 + ((seed >> 8) % (r % 10 == 0 ? 400000 : 3000));
		size_t keep = size[i] < n ? size[i] : n;
		slot[i] = realloc(slot[i], n);
		bad += slot[i] == NULL || !all(slot[i], keep, (char)(i + 1));
		memset(slot[i], i + 1, n);
		size[i] = n;
	}
	for (int i = 0; i < SLOTS; i++) {
		free(slot[i]);
	}
	check_that("malloc-churn", bad == 0, bad);
}

/* Thousands of mappings that cannot be one, as a Vulkan program's buffers are
 * (plan D5.2): they are all there, for a child as well, and can go one by one. */
#define MANY 6000

static int many_hold(char **at, int from)
{
	int right = 0;
	for (int i = 0; i < MANY; i++) {
		right += *(int *)at[i] == from + i;
	}
	return right;
}

static void check_many_mappings(void)
{
	static char *at[MANY];
	int made = 0, status = -1;
	printf("# many mappings\n");
	for (int i = 0; i < MANY; i++) {
		at[i] = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | (i % 2 ? MAP_PRIVATE : MAP_SHARED), -1, 0);
		made += at[i] != MAP_FAILED;
		if (at[i] == MAP_FAILED) {
			break;
		}
		*(int *)at[i] = i;
	}
	check_rc("all-made", made, MANY);
	if (made != MANY) {
		return;
	}
	check_rc("all-hold-theirs", many_hold(at, 0), MANY);
	pid_t child = fork();
	if (child == 0) {
		_exit(many_hold(at, 0) == MANY && munmap(at[MANY / 2], 4096) == 0 ? 0 : 1);
	}
	waitpid(child, &status, 0);
	check_rc("a-child-has-them", status, 0);
	check_rc("still-there", many_hold(at, 0), MANY);
	made = 0;
	for (int i = 0; i < MANY; i++) {
		made += munmap(at[(i * 7919L) % MANY], 4096) == 0;
	}
	check_rc("all-unmapped", made, MANY);
}

int main(void)
{
	struct sigaction sa = {.sa_handler = on_fault};
	check_start();
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	check_anonymous();
	check_refusals();
	check_protection();
	check_execute();
	check_file();
	check_untouched_file();
	check_withheld_fork();
	check_deaths();
	check_madvise();
	check_mremap();
	check_brk();
	check_stack();
	check_fork();
	check_fork_with_threads();
	check_malloc();
	check_many_mappings();
	return check_result("memory");
}
