// SPDX-License-Identifier: MIT
//
// A path is asked about, the name is changed, and the path is asked about
// again: every answer must be of the tree as it is now. Each case asks
// first, so that an answer is there to be remembered wrongly.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define DIR "/tmp/names_test.d"

/* kind is 'f', 'd', 'l' for what lstat says the path is, '-' for nothing. */
static char kind(const char *path)
{
	struct stat st;
	if (lstat(path, &st) != 0)
		return '-';
	return S_ISDIR(st.st_mode) ? 'd' : (S_ISLNK(st.st_mode) ? 'l' : 'f');
}

static void put(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	write(fd, text, strlen(text));
	close(fd);
}

/* holds says whether the path, links followed, is a file with exactly text. */
static int holds(const char *path, const char *text)
{
	char buf[64] = {0};
	int fd = open(path, O_RDONLY);
	long n = fd < 0 ? -1 : read(fd, buf, sizeof buf - 1);
	close(fd);
	return n == (long)strlen(text) && strcmp(buf, text) == 0;
}

static void check_a_name_that_comes_and_goes(void)
{
	check_that("absent", kind(DIR "/a") == '-' && access(DIR "/a", F_OK) != 0, kind(DIR "/a"));
	put(DIR "/a", "one");
	check_that("made", kind(DIR "/a") == 'f' && holds(DIR "/a", "one"), kind(DIR "/a"));
	unlink(DIR "/a");
	check_that("removed", kind(DIR "/a") == '-' && !holds(DIR "/a", "one"), kind(DIR "/a"));
	mkdir(DIR "/a", 0755);
	check_that("a_directory_now", kind(DIR "/a") == 'd', kind(DIR "/a"));
	check_that("nothing_in_it", kind(DIR "/a/b") == '-', kind(DIR "/a/b"));
	put(DIR "/a/b", "two");
	check_that("a_file_in_it", holds(DIR "/a/b", "two"), kind(DIR "/a/b"));
	unlink(DIR "/a/b");
	rmdir(DIR "/a");
	check_that("gone_again", kind(DIR "/a") == '-' && kind(DIR "/a/b") == '-', kind(DIR "/a"));
	put(DIR "/a", "three");
	check_that("a_file_where_the_directory_was", kind(DIR "/a") == 'f' && kind(DIR "/a/b") == '-' &&
							     holds(DIR "/a", "three"), kind(DIR "/a/b"));
	unlink(DIR "/a");
}

static void check_renames(void)
{
	mkdir(DIR "/old", 0755);
	mkdir(DIR "/old/deep", 0755);
	put(DIR "/old/deep/f", "inside");
	check_that("before", holds(DIR "/old/deep/f", "inside") && kind(DIR "/new/deep/f") == '-', 0);
	check_rc("rename_a_directory", rename(DIR "/old", DIR "/new"), 0);
	check_that("under_the_new_name", holds(DIR "/new/deep/f", "inside"), kind(DIR "/new/deep/f"));
	check_that("not_under_the_old", kind(DIR "/old") == '-' && kind(DIR "/old/deep/f") == '-', kind(DIR "/old/deep/f"));
	put(DIR "/x", "x's");
	put(DIR "/y", "y's");
	check_that("two_files", holds(DIR "/x", "x's") && holds(DIR "/y", "y's"), 0);
	check_rc("rename_over", rename(DIR "/x", DIR "/y"), 0);
	check_that("the_other_file_under_the_name", holds(DIR "/y", "x's") && kind(DIR "/x") == '-', kind(DIR "/x"));
	unlink(DIR "/y");
	unlink(DIR "/new/deep/f");
	rmdir(DIR "/new/deep");
	rmdir(DIR "/new");
}

static void check_links(void)
{
	char target[64] = {0};
	mkdir(DIR "/real", 0755);
	mkdir(DIR "/other", 0755);
	put(DIR "/real/f", "real");
	put(DIR "/other/f", "other");
	check_that("no_link_yet", kind(DIR "/ln") == '-' && kind(DIR "/ln/f") == '-', kind(DIR "/ln"));
	check_rc("symlink", symlink("real", DIR "/ln"), 0);
	check_that("through_the_link", kind(DIR "/ln") == 'l' && holds(DIR "/ln/f", "real"), kind(DIR "/ln"));
	check_that("readlink", readlink(DIR "/ln", target, sizeof target - 1) == 4 && strcmp(target, "real") == 0, 0);
	unlink(DIR "/ln");
	check_rc("link_elsewhere", symlink("other", DIR "/ln"), 0);
	check_that("through_the_new_link", holds(DIR "/ln/f", "other"), kind(DIR "/ln/f"));
	unlink(DIR "/ln");
	mkdir(DIR "/ln", 0755);
	check_that("a_directory_where_the_link_was", kind(DIR "/ln") == 'd' && kind(DIR "/ln/f") == '-' &&
							     readlink(DIR "/ln", target, sizeof target) == -1, kind(DIR "/ln/f"));
	rmdir(DIR "/ln");
	put(DIR "/ln", "plain");
	check_that("a_file_where_it_was", kind(DIR "/ln") == 'f' && holds(DIR "/ln", "plain") &&
						  open(DIR "/ln/f", O_RDONLY) == -1 && errno == ENOTDIR, errno);
	check_rc("hard_link", link(DIR "/ln", DIR "/hard"), 0);
	unlink(DIR "/ln");
	check_that("the_other_name_stays", kind(DIR "/ln") == '-' && holds(DIR "/hard", "plain"), kind(DIR "/hard"));
	unlink(DIR "/hard");
	unlink(DIR "/real/f");
	unlink(DIR "/other/f");
	rmdir(DIR "/real");
	rmdir(DIR "/other");
}

/* Many names, each asked, changed and asked again, so that entries are
 * pushed out and come back. */
static void check_many(void)
{
	char path[96];
	int ok = 1;
	for (int round = 0; round < 3; round++) {
		for (int i = 0; i < 600; i++) {
			snprintf(path, sizeof path, DIR "/many-%d-%04d", round % 2, i);
			ok = ok && kind(path) == '-';
			put(path, path + 20);
			ok = ok && kind(path) == 'f' && holds(path, path + 20);
		}
		for (int i = 0; i < 600; i++) {
			snprintf(path, sizeof path, DIR "/many-%d-%04d", round % 2, i);
			ok = ok && unlink(path) == 0 && kind(path) == '-';
		}
	}
	check_that("many_names_three_times", ok, errno);
}

int main(void)
{
	check_start();
	system("rm -rf " DIR);
	mkdir(DIR, 0755);
	check_a_name_that_comes_and_goes();
	check_renames();
	check_links();
	check_many();
	system("rm -rf " DIR);
	return check_result("names");
}
