// SPDX-License-Identifier: MIT
//
// kbench: the cost of the kernel's everyday services, in nanoseconds each.
//
//   kbench [file, default /proc/self/exe] [threads, default 4] [rounds [one service alone: nothing door map fresh rights open stat read filemap yield poll pipes futex thread process create replace]]
//
// One line a service: "name ns_each"; then the same memory services again
// from several threads at once ("xN" lines: nanoseconds each as one thread
// sees it, so a kernel that lets them run side by side stays near the
// one-thread figure and one that makes them queue multiplies it).
#define _GNU_SOURCE
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PAGE 4096u

static const char *file_path = "/proc/self/exe";

static uint64_t now_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

typedef void (*service)(uint32_t rounds);

static void a_call_that_does_nothing(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++)
		syscall(SYS_getppid);
}

/* A call the kernel answers without its lock (kernel/fastcall.h): what entering and leaving the kernel costs
 * when nothing else is done. */
static void a_call_answered_at_the_door(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++)
		syscall(SYS_getpid);
}

static void the_clock(uint32_t rounds)
{
	struct timespec t;
	for (uint32_t i = 0; i < rounds; i++)
		clock_gettime(CLOCK_MONOTONIC, &t);
}

static void a_mapping_made_and_dropped(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++) {
		void *p = mmap(NULL, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		munmap(p, 16 * PAGE);
	}
}

/* Sixteen fresh pages written: the figure printed is divided by 16 by the caller's name. */
static void sixteen_fresh_pages(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++) {
		volatile char *p = mmap(NULL, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		for (uint32_t k = 0; k < 16; k++)
			p[k * PAGE] = 1;
		munmap((void *)p, 16 * PAGE);
	}
}

static void rights_changed_twice(uint32_t rounds)
{
	void *p = mmap(NULL, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	memset(p, 1, 16 * PAGE);
	for (uint32_t i = 0; i < rounds; i++) {
		mprotect(p, 16 * PAGE, PROT_READ);
		mprotect(p, 16 * PAGE, PROT_READ | PROT_WRITE);
	}
	munmap(p, 16 * PAGE);
}

static void a_file_opened_and_closed(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++)
		close(open(file_path, O_RDONLY | O_CLOEXEC));
}

static void a_file_asked_about(uint32_t rounds)
{
	struct stat st;
	for (uint32_t i = 0; i < rounds; i++)
		stat(file_path, &st);
}

static void a_page_read_from_a_file(uint32_t rounds)
{
	char buf[PAGE];
	int fd = open(file_path, O_RDONLY);
	for (uint32_t i = 0; i < rounds; i++)
		pread(fd, buf, sizeof buf, (off_t)(i % 16u) * PAGE);
	close(fd);
}

/* Sixteen pages of a file mapped, read and dropped. */
static void sixteen_pages_of_a_file(uint32_t rounds)
{
	int fd = open(file_path, O_RDONLY);
	volatile char sink = 0;
	for (uint32_t i = 0; i < rounds; i++) {
		volatile char *p = mmap(NULL, 16 * PAGE, PROT_READ, MAP_PRIVATE, fd, 0);
		for (uint32_t k = 0; k < 16; k++)
			sink += p[k * PAGE];
		munmap((void *)p, 16 * PAGE);
	}
	close(fd);
}

/* A file made, written a little, renamed over another and removed: what a program that keeps its state in
 * files does all day (in the directory of `file_path` with ".kbench" after it). */
static void a_file_made_renamed_and_removed(uint32_t rounds)
{
	char a[300], b[300];
	snprintf(a, sizeof a, "%s.kbench.a", file_path);
	snprintf(b, sizeof b, "%s.kbench.b", file_path);
	for (uint32_t i = 0; i < rounds; i++) {
		int fd = open(a, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		write(fd, "kbench\n", 7);
		close(fd);
		rename(a, b);
		unlink(b);
	}
}

static void a_file_made_and_removed(uint32_t rounds)
{
	char a[300];
	snprintf(a, sizeof a, "%s.kbench.c", file_path);
	for (uint32_t i = 0; i < rounds; i++) {
		close(open(a, O_WRONLY | O_CREAT | O_TRUNC, 0600));
		unlink(a);
	}
}

static void the_hart_given_up(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++)
		sched_yield();
}

static void a_ready_descriptor_polled(uint32_t rounds)
{
	int p[2];
	struct pollfd q;
	pipe(p);
	write(p[1], "x", 1);
	q.fd = p[0], q.events = POLLIN;
	for (uint32_t i = 0; i < rounds; i++)
		poll(&q, 1, 0);
	close(p[0]), close(p[1]);
}

/* Two threads pass a byte back and forth through two pipes: two sleeps and two wakes a round. */
static int there[2], back[2];

static void *the_other_end(void *arg)
{
	char c;
	(void)arg;
	while (read(there[0], &c, 1) == 1 && c != 'q')
		write(back[1], &c, 1);
	return NULL;
}

static void a_byte_there_and_back(uint32_t rounds)
{
	pthread_t t;
	char c = 'x';
	pipe(there), pipe(back);
	pthread_create(&t, NULL, the_other_end, NULL);
	for (uint32_t i = 0; i < rounds; i++) {
		write(there[1], &c, 1);
		read(back[0], &c, 1);
	}
	write(there[1], "q", 1);
	pthread_join(t, NULL);
	close(there[0]), close(there[1]), close(back[0]), close(back[1]);
}

/* The same through a mutex and two conditions: futexes. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t turned = PTHREAD_COND_INITIALIZER;
static int whose, stop;

static void *the_other_waiter(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&lock);
	while (!stop) {
		while (whose != 1 && !stop)
			pthread_cond_wait(&turned, &lock);
		whose = 0;
		pthread_cond_broadcast(&turned);
	}
	pthread_mutex_unlock(&lock);
	return NULL;
}

static void a_turn_there_and_back(uint32_t rounds)
{
	pthread_t t;
	whose = 0, stop = 0;
	pthread_create(&t, NULL, the_other_waiter, NULL);
	pthread_mutex_lock(&lock);
	for (uint32_t i = 0; i < rounds; i++) {
		whose = 1;
		pthread_cond_broadcast(&turned);
		while (whose != 0)
			pthread_cond_wait(&turned, &lock);
	}
	stop = 1;
	pthread_cond_broadcast(&turned);
	pthread_mutex_unlock(&lock);
	pthread_join(t, NULL);
}

static void *nothing(void *arg)
{
	return arg;
}

static void a_thread_made_and_joined(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++) {
		pthread_t t;
		pthread_create(&t, NULL, nothing, NULL);
		pthread_join(t, NULL);
	}
}

static void a_process_made_and_reaped(uint32_t rounds)
{
	for (uint32_t i = 0; i < rounds; i++) {
		pid_t p = fork();
		if (p == 0)
			_exit(0);
		waitpid(p, NULL, 0);
	}
}

static void one(const char *name, service s, uint32_t rounds, uint32_t per_round)
{
	uint64_t t0 = now_ns();
	s(rounds);
	printf("%-34s %8llu\n", name, (unsigned long long)((now_ns() - t0) / rounds / per_round));
}

struct crowd {
	service s;
	uint32_t rounds;
};

static void *one_of_the_crowd(void *arg)
{
	struct crowd *c = arg;
	c->s(c->rounds);
	return NULL;
}

static void many(const char *name, service s, uint32_t rounds, uint32_t per_round, uint32_t threads)
{
	pthread_t t[16];
	struct crowd c = {s, rounds};
	char label[64];
	uint64_t t0 = now_ns();
	for (uint32_t i = 0; i < threads; i++)
		pthread_create(&t[i], NULL, one_of_the_crowd, &c);
	for (uint32_t i = 0; i < threads; i++)
		pthread_join(t[i], NULL);
	snprintf(label, sizeof label, "x%u %s", threads, name);
	printf("%-34s %8llu\n", label, (unsigned long long)((now_ns() - t0) / rounds / per_round));
}

int main(int argc, char **argv)
{
	uint32_t threads = argc > 2 ? (uint32_t)atoi(argv[2]) : 4u;
	if (argc > 1)
		file_path = argv[1];
	threads = threads > 16u ? 16u : threads;
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc > 4) { /* one service alone, for counting what the kernel does for it: <rounds> <name> */
		static const struct {
			const char *name;
			service s;
		} alone[] = {{"nothing", a_call_that_does_nothing}, {"door", a_call_answered_at_the_door}, {"map", a_mapping_made_and_dropped}, {"fresh", sixteen_fresh_pages},
			     {"rights", rights_changed_twice},     {"open", a_file_opened_and_closed},   {"stat", a_file_asked_about},
			     {"read", a_page_read_from_a_file},    {"filemap", sixteen_pages_of_a_file}, {"yield", the_hart_given_up},
			     {"poll", a_ready_descriptor_polled},  {"pipes", a_byte_there_and_back},     {"futex", a_turn_there_and_back},
			     {"thread", a_thread_made_and_joined}, {"process", a_process_made_and_reaped},
			     {"create", a_file_made_and_removed},   {"replace", a_file_made_renamed_and_removed}};
		for (uint32_t i = 0; i < sizeof alone / sizeof alone[0]; i++)
			if (strcmp(argv[4], alone[i].name) == 0)
				one(alone[i].name, alone[i].s, (uint32_t)atoi(argv[3]), 1);
		return 0;
	}
	if (argc > 3) {
		one("call_that_does_nothing", a_call_that_does_nothing, (uint32_t)atoi(argv[3]), 1);
		return 0;
	}
	one("call_that_does_nothing", a_call_that_does_nothing, 200000, 1);
	one("clock", the_clock, 200000, 1);
	one("mapping_made_and_dropped", a_mapping_made_and_dropped, 20000, 1);
	one("fresh_page_written", sixteen_fresh_pages, 5000, 16);
	one("rights_changed", rights_changed_twice, 20000, 2);
	one("file_opened_and_closed", a_file_opened_and_closed, 5000, 1);
	one("file_asked_about", a_file_asked_about, 10000, 1);
	one("page_read_from_a_file", a_page_read_from_a_file, 20000, 1);
	one("file_page_mapped_and_read", sixteen_pages_of_a_file, 3000, 16);
	one("hart_given_up", the_hart_given_up, 50000, 1);
	one("ready_descriptor_polled", a_ready_descriptor_polled, 50000, 1);
	one("byte_there_and_back (pipes)", a_byte_there_and_back, 5000, 1);
	one("turn_there_and_back (futex)", a_turn_there_and_back, 5000, 1);
	one("thread_made_and_joined", a_thread_made_and_joined, 2000, 1);
	one("process_made_and_reaped", a_process_made_and_reaped, 300, 1);
	many("call_that_does_nothing", a_call_that_does_nothing, 200000, 1, threads);
	many("mapping_made_and_dropped", a_mapping_made_and_dropped, 20000, 1, threads);
	many("fresh_page_written", sixteen_fresh_pages, 5000, 16, threads);
	many("rights_changed", rights_changed_twice, 20000, 2, threads);
	many("file_opened_and_closed", a_file_opened_and_closed, 5000, 1, threads);
	many("page_read_from_a_file", a_page_read_from_a_file, 20000, 1, threads);
	many("file_page_mapped_and_read", sixteen_pages_of_a_file, 3000, 16, threads);
	many("hart_given_up", the_hart_given_up, 50000, 1, threads);
	return 0;
}
