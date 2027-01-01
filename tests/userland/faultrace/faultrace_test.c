// SPDX-License-Identifier: MIT
//
// Fresh pages keep every store (plan K4.3, step 4b). With a lock for each
// address space, a load or a store on a page that is not there yet is
// served without the kernel lock. What that must not cost:
//
//   - a page two threads touch for the first time at the same moment is
//     one page: a store by each is there afterwards (backed twice, one of
//     them would be lost);
//   - pages touched while other threads map, unmap and change rights of
//     their own regions hold what was written;
//   - a fork in the middle gives the child the pages as they were, and the
//     parent goes on writing its own.
//
// Regions are under 2 MiB and so never given as one huge page: each page
// is its own fault. One static binary for Linux, the reference, and
// minikern.
//   faultrace_test [rounds, default 300]
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define PAGE 4096ul
#define TOUCHERS 4
#define PAGES 192ul /* 768 KiB: under a huge page */
#define SLOTS 64ul  /* places in a page, each thread its own */

static pthread_barrier_t start, finish;
static volatile uint64_t *region;
static volatile int rounds_left, stop_the_mappers;
static long lost_stores, wrong_pages, children_wrong, mappers_failed;

static uint64_t mark(unsigned long round, unsigned long page, int who)
{
	return 0x9e3779b97f4a7c15ull * (round + 1) + page * 131 + (uint64_t)who;
}

/* Every page of the region, at the same moment as the others: each thread
 * stores into its own slots of every page. */
static void *toucher(void *arg)
{
	int who = (int)(intptr_t)arg;
	for (unsigned long round = 0;; round++) {
		pthread_barrier_wait(&start);
		if (rounds_left == 0)
			return NULL;
		for (unsigned long p = 0; p < PAGES; p++) {
			volatile uint64_t *page = region + p * (PAGE / 8);
			for (unsigned long s = (unsigned long)who; s < SLOTS; s += TOUCHERS)
				page[s] = mark(round, p, who);
		}
		pthread_barrier_wait(&finish);
	}
}

/* Regions of its own made, written, given other rights and unmapped, for
 * as long as the touchers run. */
static void *mapper(void *arg)
{
	unsigned long n = (unsigned long)(intptr_t)arg;
	while (!stop_the_mappers) {
		unsigned long bytes = (8 + n % 24) * PAGE;
		volatile char *m = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) {
			mappers_failed++;
			continue;
		}
		for (unsigned long at = 0; at < bytes; at += PAGE)
			m[at] = (char)(at / PAGE + n);
		mprotect((void *)m, bytes / 2, PROT_READ);
		for (unsigned long at = 0; at < bytes; at += PAGE)
			mappers_failed += m[at] != (char)(at / PAGE + n);
		munmap((void *)m, bytes);
		n++;
	}
	return NULL;
}

/* What the round's stores left: every slot of every page its thread's mark. */
static long wrong_slots(unsigned long round)
{
	long wrong = 0;
	for (unsigned long p = 0; p < PAGES; p++)
		for (unsigned long s = 0; s < SLOTS; s++)
			wrong += region[p * (PAGE / 8) + s] != mark(round, p, (int)(s % TOUCHERS));
	return wrong;
}

/* A child made while the region is whole: it sees the round's pages, and
 * what it writes is its own. */
static void fork_and_look(unsigned long round)
{
	pid_t child = fork();
	int status = 0;
	if (child == 0) {
		long wrong = wrong_slots(round);
		region[0] = 1; /* the child's copy, not the parent's */
		_exit(wrong == 0 ? 0 : 1);
	}
	if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
		children_wrong++;
	if (region[0] != mark(round, 0, 0))
		wrong_pages++;
}

static void one_round(unsigned long round)
{
	region = mmap(NULL, PAGES * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (region == MAP_FAILED) {
		wrong_pages++;
		region = NULL;
		return;
	}
	pthread_barrier_wait(&start);
	pthread_barrier_wait(&finish);
	lost_stores += wrong_slots(round);
	if (round % 16 == 0)
		fork_and_look(round);
	munmap((void *)region, PAGES * PAGE);
}

int main(int argc, char **argv)
{
	pthread_t touchers[TOUCHERS], mappers[2];
	unsigned long rounds = argc > 1 ? strtoul(argv[1], NULL, 10) : 300;
	check_start();
	pthread_barrier_init(&start, NULL, TOUCHERS + 1);
	pthread_barrier_init(&finish, NULL, TOUCHERS + 1);
	rounds_left = 1;
	for (int i = 0; i < TOUCHERS; i++)
		pthread_create(&touchers[i], NULL, toucher, (void *)(intptr_t)i);
	for (int i = 0; i < 2; i++)
		pthread_create(&mappers[i], NULL, mapper, (void *)(intptr_t)(i * 7));
	for (unsigned long round = 0; round < rounds; round++) {
		one_round(round);
		if (region == NULL)
			break;
	}
	rounds_left = 0;
	pthread_barrier_wait(&start);
	stop_the_mappers = 1;
	for (int i = 0; i < TOUCHERS; i++)
		pthread_join(touchers[i], NULL);
	for (int i = 0; i < 2; i++)
		pthread_join(mappers[i], NULL);
	check_that("every_store_is_there", lost_stores == 0, lost_stores);
	check_that("regions_mapped_and_kept", wrong_pages == 0, wrong_pages);
	check_that("forked_children_saw_the_pages", children_wrong == 0, children_wrong);
	check_that("the_mappers_own_pages", mappers_failed == 0, mappers_failed);
	return check_result("faultrace");
}
