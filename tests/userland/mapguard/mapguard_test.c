// SPDX-License-Identifier: MIT
//
// A reservation whose middle is mapped keeps its guard pages (2026-12-27).
// A thread's stack with a guard page on each side is made this way: a range
// reserved with no rights, its middle mapped at a fixed address. Whatever
// is mapped and unmapped beside it afterwards, a new mapping may not be put
// over a guard page: unmapping the stack would then take the new mapping's
// memory with it (Firefox died of exactly that). One static binary for
// Linux, the reference, and minikern.
//
// And the records of mappings survive another thread's unmapping of a shared
// file (the same day, the cause of the first): giving the file back writes
// it out, which sleeps, and the kernel went on removing at an index the
// sleep had made another region's. A buffer whose record went is the next
// mmap's place, and reads zeroes or faults.
//   mapguard_test [file to map, default /tmp/mapguard.bin]
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define PAGE 4096ul
#define RESERVED (0x203000ul)
#define MIDDLE (0x200008ul)
#define STACK (0x208000ul)
#define BUFFER (0x80014ul)

static char *anon(void *at, unsigned long bytes, int prot, int fixed)
{
	return mmap(at, bytes, prot, MAP_PRIVATE | MAP_ANONYMOUS | (fixed ? MAP_FIXED : 0), -1, 0);
}

/* A stack as musl's pthread_create makes one: reserved, then given rights
 * above its guard. */
static char *stack_like(void)
{
	char *s = anon(NULL, STACK, PROT_NONE, 0);
	if (s != MAP_FAILED)
		mprotect(s + 2 * PAGE, STACK - 2 * PAGE, PROT_READ | PROT_WRITE);
	return s;
}

static int apart(const char *a, unsigned long a_bytes, const char *b, unsigned long b_bytes)
{
	return a + a_bytes <= b || b + b_bytes <= a;
}

/* The buffer is put somewhere, written whole, and must survive the unmapping
 * of the reservation it was put next to. */
static void a_buffer_beside_the_reservation(char *reserved)
{
	unsigned long whole = (BUFFER + PAGE - 1) / PAGE * PAGE;
	char *buffer = anon(NULL, BUFFER, PROT_READ | PROT_WRITE, 0);
	check_that("buffer_mapped", buffer != MAP_FAILED, errno);
	check_that("buffer_is_apart_from_the_reservation", apart(buffer, whole, reserved, RESERVED),
		   (long)(reserved - buffer));
	memset(buffer, 0x5a, BUFFER);
	check_rc("reservation_unmapped", munmap(reserved, RESERVED), 0);
	check_that("buffer_last_byte_survives", (unsigned char)buffer[BUFFER - 1] == 0x5a, buffer[BUFFER - 1]);
	check_that("buffer_first_byte_survives", (unsigned char)buffer[0] == 0x5a, buffer[0]);
	munmap(buffer, BUFFER);
}

#define FILE_BYTES (256ul * 1024)
#define FILE_ROUNDS 200
#define BUFFERS 48
#define BUFFER_PAGES_MOST 24ul

static const char *shared_path = "/tmp/mapguard.bin";
static volatile int file_rounds_done;

/* Maps the file shared, writes it and lets it go: the unmapping holds the
 * last reference, so it is the one that writes the file out. */
static void *map_and_unmap_a_shared_file(void *unused)
{
	(void)unused;
	for (int round = 0; round < FILE_ROUNDS; round++) {
		int fd = open(shared_path, O_RDWR | O_CREAT, 0600);
		char *at;
		if (fd < 0 || ftruncate(fd, FILE_BYTES) != 0)
			break;
		at = mmap(NULL, FILE_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		close(fd);
		if (at == MAP_FAILED)
			break;
		memset(at, round, FILE_BYTES);
		munmap(at, FILE_BYTES);
		file_rounds_done = round + 1;
	}
	file_rounds_done = FILE_ROUNDS + 1;
	return NULL;
}

struct buffer {
	unsigned char *at;
	unsigned long bytes;
	unsigned char fill;
};

/* How many bytes of a buffer are not what was written there. */
static long wrong_bytes(const struct buffer *b)
{
	long wrong = 0;
	for (unsigned long i = 0; i < b->bytes; i += 512)
		wrong += b->at[i] != b->fill;
	return wrong;
}

static void fill_anew(struct buffer *b, unsigned int turn)
{
	if (b->at != NULL)
		munmap(b->at, b->bytes);
	b->bytes = (1 + turn % BUFFER_PAGES_MOST) * PAGE;
	b->fill = (unsigned char)(1 + turn % 250);
	b->at = (unsigned char *)anon(NULL, b->bytes, PROT_READ | PROT_WRITE, 0);
	memset(b->at, b->fill, b->bytes);
}

/* Buffers come and go while the other thread unmaps its file; every one
 * that stands must keep what was written to it. */
static void records_survive_a_sleeping_unmap(void)
{
	static struct buffer buffers[BUFFERS];
	pthread_t mapper;
	long wrong = 0;
	unsigned int turn = 0;
	for (unsigned int i = 0; i < BUFFERS; i++)
		fill_anew(&buffers[i], turn++);
	check_rc("thread_started", pthread_create(&mapper, NULL, map_and_unmap_a_shared_file, NULL), 0);
	while (file_rounds_done <= FILE_ROUNDS && wrong == 0) {
		fill_anew(&buffers[(turn * 7u) % BUFFERS], turn);
		turn++;
		for (unsigned int i = 0; i < BUFFERS && turn % 8u == 0; i++)
			wrong += wrong_bytes(&buffers[i]);
	}
	pthread_join(mapper, NULL);
	unlink(shared_path);
	check_that("file_rounds_done", file_rounds_done == FILE_ROUNDS + 1, file_rounds_done);
	check_that("buffers_kept_their_bytes", wrong == 0, wrong);
}

int main(int argc, char **argv)
{
	char *reserved, *middle, *first, *second;
	check_start();
	shared_path = argc > 1 ? argv[1] : shared_path;
	reserved = anon(NULL, RESERVED, PROT_NONE, 0);
	check_that("reserved", reserved != MAP_FAILED, errno);
	middle = anon(reserved + PAGE, MIDDLE, PROT_READ | PROT_WRITE, 1);
	check_that("middle_mapped_where_asked", middle == reserved + PAGE, errno);
	first = stack_like();
	second = stack_like();
	check_that("stacks_made", first != MAP_FAILED && second != MAP_FAILED, errno);
	check_rc("second_stack_unmapped", munmap(second, STACK), 0);
	check_rc("first_stack_unmapped", munmap(first, STACK), 0);
	a_buffer_beside_the_reservation(reserved);
	records_survive_a_sleeping_unmap();
	return check_result("mapguard");
}
