// SPDX-License-Identifier: MIT
//
// A file mapped MAP_SHARED for writing is one memory for everybody who maps
// it, and the file itself afterwards: stores are seen through a second
// mapping, in a child, by a read of the file, and by whoever opens the file
// when the mappings are gone; a write through a descriptor is seen in the
// mapping. The sequence at the end is the one SQLite's write-ahead log runs
// on its -shm file.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define DIR "/tmp/sharedmap_test.d"
#define F DIR "/f"
#define SHM DIR "/db-shm"
#define PAGE 4096
#define REGION 32768

/* make_file leaves a file of n bytes of `fill` and gives it open read-write. */
static int make_file(const char *path, int n, char fill)
{
	char block[PAGE];
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	memset(block, fill, sizeof block);
	for (int done = 0; fd >= 0 && done < n; done += PAGE)
		write(fd, block, n - done < PAGE ? n - done : PAGE);
	return fd;
}

/* file_byte reads one byte of the file by a descriptor of its own. */
static int file_byte(const char *path, off_t at)
{
	unsigned char c = 0;
	int fd = open(path, O_RDONLY);
	long got = pread(fd, &c, 1, at);
	close(fd);
	return got == 1 ? c : -1;
}

static void check_one_memory(void)
{
	int fd = make_file(F, 2 * PAGE, 'a'), other = open(F, O_RDWR);
	char *one = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	char *two = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, other, 0);
	char c = 0;
	check_that("mapped", one != MAP_FAILED && two != MAP_FAILED, errno);
	if (one == MAP_FAILED || two == MAP_FAILED)
		exit(check_result("sharedmap"));
	check_that("holds_the_file", one[0] == 'a' && one[2 * PAGE - 1] == 'a', one[0]);
	one[10] = 'X';
	two[PAGE + 10] = 'Y';
	check_that("second_mapping_sees", two[10] == 'X' && one[PAGE + 10] == 'Y', two[10]);
	check_that("read_sees", pread(fd, &c, 1, 10) == 1 && c == 'X', c);
	check_that("another_descriptor_reads", file_byte(F, PAGE + 10) == 'Y', file_byte(F, PAGE + 10));
	check_rc("pwrite", pwrite(other, "Z", 1, 20), 1);
	check_that("mapping_sees_a_write", one[20] == 'Z' && two[20] == 'Z', one[20]);
	check_that("write_kept_the_stores", one[10] == 'X' && one[PAGE + 10] == 'Y', one[10]);
	check_rc("msync", msync(one, 2 * PAGE, MS_SYNC), 0);
	check_rc("msync_unaligned", msync(one + 1, PAGE, MS_SYNC), -EINVAL);
	check_rc("msync_both", msync(one, PAGE, MS_SYNC | MS_ASYNC), -EINVAL);
	munmap(one, 2 * PAGE);
	two[30] = 'W';
	munmap(two, 2 * PAGE);
	close(fd);
	close(other);
	check_that("file_has_it", file_byte(F, 10) == 'X' && file_byte(F, PAGE + 10) == 'Y' &&
				       file_byte(F, 20) == 'Z' && file_byte(F, 30) == 'W', file_byte(F, 30));
	check_that("file_is_no_longer", file_byte(F, 2 * PAGE) == -1, 0);
}

static void check_a_child_shares(void)
{
	int fd = make_file(F, PAGE, 'b'), status = -1;
	char *at = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	pid_t pid;
	if (at == MAP_FAILED) {
		check_that("child_mapped", 0, errno);
		return;
	}
	pid = fork();
	if (pid == 0) {
		int mine = open(F, O_RDWR);
		char *again = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, mine, 0);
		at[1] = 'C';
		if (again != MAP_FAILED)
			again[2] = 'D';
		_exit(again != MAP_FAILED && again[1] == 'C' ? 0 : 1);
	}
	waitpid(pid, &status, 0);
	check_that("child_ran", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);
	check_that("parent_sees_the_child", at[1] == 'C' && at[2] == 'D', at[2]);
	check_that("file_has_it_while_mapped", file_byte(F, 2) == 'D', file_byte(F, 2));
	munmap(at, PAGE);
	close(fd);
}

static void check_read_only(void)
{
	int rw = make_file(F, PAGE, 'c'), ro = open(F, O_RDONLY);
	char *writer = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, rw, 0);
	char *reader = mmap(NULL, PAGE, PROT_READ, MAP_SHARED, ro, 0);
	check_that("both_mapped", writer != MAP_FAILED && reader != MAP_FAILED, errno);
	if (writer == MAP_FAILED || reader == MAP_FAILED)
		return;
	writer[5] = 'R';
	check_that("reader_sees_the_writer", reader[5] == 'R', reader[5]);
	check_rc("reader_may_not_write", mprotect(reader, PAGE, PROT_READ | PROT_WRITE), -EACCES);
	check_rc("no_writable_map_of_a_read_descriptor",
		 (long)mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, ro, 0), -EACCES);
	munmap(writer, PAGE);
	munmap(reader, PAGE);
	close(rw);
	close(ro);
}

static void check_truncate_and_unlink(void)
{
	int fd = make_file(F, PAGE, 'd');
	struct stat st;
	char *at = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (at == MAP_FAILED) {
		check_that("truncate_mapped", 0, errno);
		return;
	}
	check_rc("ftruncate", ftruncate(fd, 100), 0);
	check_that("cut_part_is_zero", at[99] == 'd' && at[100] == 0 && at[PAGE - 1] == 0, at[100]);
	at[50] = 'T';
	check_rc("unlink_while_mapped", unlink(F), 0);
	at[51] = 'U';
	munmap(at, PAGE);
	close(fd);
	check_rc("stays_removed", stat(F, &st), -ENOENT);
	fd = make_file(F, PAGE, 'e');
	at = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	check_that("a_new_file_is_new", at != MAP_FAILED && at[50] == 'e' && at[51] == 'e', 0);
	munmap(at, PAGE);
	close(fd);
}

/* region_of grows the file to hold region n as SQLite does (a byte written
 * at the end of each page) and maps the region. */
static char *region_of(int fd, int n)
{
	struct stat st;
	fstat(fd, &st);
	for (off_t at = st.st_size / PAGE * PAGE + PAGE - 1; at < (off_t)(n + 1) * REGION; at += PAGE)
		pwrite(fd, "", 1, at);
	return mmap(NULL, REGION, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)n * REGION);
}

/* What two connections to one write-ahead log do with its index file. */
static void check_the_wal_index_sequence(void)
{
	int first = open(SHM, O_RDWR | O_CREAT | O_NOFOLLOW, 0644), second;
	struct flock dms = {.l_type = F_WRLCK, .l_whence = SEEK_SET, .l_start = 128, .l_len = 1};
	struct stat st;
	char *a0, *a1, *b0, *b1;
	check_rc("lock_the_file", fcntl(first, F_SETLK, &dms), 0);
	check_rc("cut_to_three", ftruncate(first, 3), 0);
	dms.l_type = F_RDLCK;
	check_rc("share_the_lock", fcntl(first, F_SETLK, &dms), 0);
	a0 = region_of(first, 0);
	second = open(SHM, O_RDWR | O_CREAT | O_NOFOLLOW, 0644);
	b0 = region_of(second, 0);
	check_that("first_region_twice", a0 != MAP_FAILED && b0 != MAP_FAILED, errno);
	if (a0 == MAP_FAILED || b0 == MAP_FAILED)
		return;
	check_that("starts_zero", a0[0] == 0 && a0[REGION - 1] == 0, a0[0]);
	memcpy(a0, "wal-index header", 16);
	check_that("other_connection_sees_the_header", memcmp(b0, "wal-index header", 16) == 0, b0[0]);
	a1 = region_of(first, 1);
	b1 = region_of(second, 1);
	check_that("second_region_twice", a1 != MAP_FAILED && b1 != MAP_FAILED, errno);
	if (a1 != MAP_FAILED && b1 != MAP_FAILED) {
		b1[REGION - 1] = 'h';
		check_that("second_region_is_shared", a1[REGION - 1] == 'h', a1[REGION - 1]);
		check_that("first_region_is_as_it_was", memcmp(a0, "wal-index header", 16) == 0, a0[0]);
		munmap(a1, REGION);
		munmap(b1, REGION);
	}
	check_that("file_grew", fstat(first, &st) == 0 && st.st_size == 2 * REGION, st.st_size);
	munmap(a0, REGION);
	munmap(b0, REGION);
	close(second);
	check_rc("remove_the_index", unlink(SHM), 0);
	close(first);
}

int main(void)
{
	check_start();
	system("rm -rf " DIR);
	mkdir(DIR, 0755);
	check_one_memory();
	check_a_child_shares();
	check_read_only();
	check_truncate_and_unlink();
	check_the_wal_index_sequence();
	system("rm -rf " DIR);
	return check_result("sharedmap");
}
