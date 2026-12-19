// SPDX-License-Identifier: MIT
//
// K2.3: the uncached alias of memory, on the board (kernel/aliastest.h). Reads
// /proc/uncached_alias from one CPU after another, with nothing between, so
// that each read finds what the one before left dirty in another hart's cache:
// flushed from here, it must be in memory.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define FILE_NAME "/proc/uncached_alias"
#define ROUNDS 200

static const char *const facts[] = {
	"alias_write_is_in_memory=1024/1024",
	"cached_write_seen_flushed=1024/1024", "alias_read_is_fresh=1024/1024",
	"cached_read_after_sync=1024/1024", "amoadd=trap cause=7", "lr=trap cause=5", "lr_sc=trap cause=7",
};
#define FACTS (int)(sizeof facts / sizeof facts[0])

static int read_on(int cpu, char *buf, size_t room)
{
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	sched_setaffinity(0, sizeof set, &set);
	int fd = open(FILE_NAME, O_RDONLY);
	long n = fd < 0 ? -1 : read(fd, buf, room - 1);
	close(fd);
	buf[n > 0 ? n : 0] = '\0';
	return n > 0;
}

int main(void)
{
	static char buf[4096];
	int held[FACTS] = {0}, crossed = 0, dirty = 0, flushed = 0, needed = 0;
	check_start();
	if (access(FILE_NAME, F_OK) != 0) {
		printf("there is no %s here\n", FILE_NAME);
		return check_result("alias");
	}
	for (int round = 0; round < ROUNDS; round++) {
		int wrote, by, before, after, all, seen = 1024;
		if (!read_on(round % 4, buf, sizeof buf)) {
			break;
		}
		for (int i = 0; i < FACTS; i++) {
			held[i] += strstr(buf, facts[i]) != NULL;
		}
		// A cache may write a line back early, so not "none", but never all.
		const char *early = strstr(buf, "cached_write_seen_unflushed=");
		needed += early != NULL && sscanf(early, "cached_write_seen_unflushed=%d/", &seen) == 1 && seen < 1024;
		if (sscanf(buf, "other_hart wrote=%d flushed_by=%d seen_before=%d/%*d seen_after=%d/%d", &wrote, &by, &before, &after, &all) == 5) {
			crossed++;
			dirty += before < all;
			flushed += after == all;
		}
	}
	for (int i = 0; i < FACTS; i++) {
		check_rc(facts[i], held[i], ROUNDS);
	}
	check_rc("a-cached-write-needs-its-flush", needed, ROUNDS);
	printf("# %d reads found another hart's data; %d times some was still only in its cache\n", crossed, dirty);
	check_that("some-was-still-dirty-there", dirty > 0, dirty);
	check_rc("flushed-from-here-it-is-in-memory", flushed, crossed);
	return check_result("alias");
}
