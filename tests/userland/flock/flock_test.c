// SPDX-License-Identifier: MIT
//
// flock (2027-01-01): Mesa's shader cache locks each entry it writes and
// gives the entry up when the lock fails; minikern had no such call, and
// nothing Mesa compiled was kept from one start of a program to the next.
// What is checked is what Linux does: a lock is the open file
// description's. One static binary for Linux, the reference, and minikern.
//   flock_test [folder, default /tmp]
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

static char path[256];

static long ms_now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void shared_and_exclusive(void)
{
	int a = open(path, O_RDWR | O_CREAT, 0644), b = open(path, O_RDONLY), c = open(path, O_WRONLY);
	check_that("three_descriptions", a >= 0 && b >= 0 && c >= 0, errno);
	check_rc("first_takes_it_shared", flock(a, LOCK_SH), 0);
	check_rc("a_reader_shares_it", flock(b, LOCK_SH | LOCK_NB), 0);
	check_rc("a_third_may_not_have_it_alone", flock(c, LOCK_EX | LOCK_NB), -EWOULDBLOCK);
	check_rc("the_reader_lets_go", flock(b, LOCK_UN), 0);
	check_rc("still_not_alone", flock(c, LOCK_EX | LOCK_NB), -EWOULDBLOCK);
	check_rc("the_first_lets_go", flock(a, LOCK_UN), 0);
	check_rc("now_alone", flock(c, LOCK_EX | LOCK_NB), 0);
	check_rc("and_again_is_the_same_lock", flock(c, LOCK_EX | LOCK_NB), 0);
	check_rc("nobody_shares_with_it", flock(a, LOCK_SH | LOCK_NB), -EWOULDBLOCK);
	check_rc("made_shared", flock(c, LOCK_SH), 0);
	check_rc("then_others_share", flock(a, LOCK_SH | LOCK_NB), 0);
	check_rc("an_unknown_operation", flock(a, 64), -EINVAL);
	check_rc("no_such_descriptor", flock(999, LOCK_SH), -EBADF);
	close(a), close(b), close(c);
}

static void the_lock_is_the_descriptions(void)
{
	int a = open(path, O_RDWR), other = open(path, O_RDWR), twin = dup(a), status = 0;
	pid_t child;
	check_rc("held_alone", flock(a, LOCK_EX), 0);
	check_rc("its_twin_holds_the_same", flock(twin, LOCK_EX | LOCK_NB), 0);
	close(twin);
	check_rc("closing_the_twin_keeps_it", flock(other, LOCK_EX | LOCK_NB), -EWOULDBLOCK);
	child = fork();
	if (child == 0) {
		int mine = open(path, O_RDWR); /* the child's own description is shut out */
		int shut = flock(mine, LOCK_EX | LOCK_NB) == -1 && errno == EWOULDBLOCK;
		int same = flock(a, LOCK_EX | LOCK_NB) == 0; /* the inherited one is the holder */
		_exit(shut && same ? 0 : 1);
	}
	waitpid(child, &status, 0);
	check_that("a_child_shares_the_description", WIFEXITED(status) && WEXITSTATUS(status) == 0, status);
	check_rc("the_childs_exit_keeps_it", flock(other, LOCK_EX | LOCK_NB), -EWOULDBLOCK);
	close(a);
	check_rc("the_last_close_lets_go", flock(other, LOCK_EX | LOCK_NB), 0);
	close(other);
}

static void a_wait_ends_when_the_holder_lets_go(void)
{
	int a = open(path, O_RDWR), status = 0;
	long began, took;
	pid_t child = fork();
	if (child == 0) {
		int mine = open(path, O_RDWR);
		flock(mine, LOCK_EX);
		usleep(300000);
		_exit(0); /* its description goes with it */
	}
	usleep(100000);
	began = ms_now();
	check_rc("waited_for", flock(a, LOCK_EX), 0);
	took = ms_now() - began;
	check_that("for_about_as_long_as_it_was_held", took >= 100 && took < 1500, took);
	waitpid(child, &status, 0);
	close(a);
}

int main(int argc, char **argv)
{
	check_start();
	snprintf(path, sizeof path, "%s/flock_test.%d", argc > 1 ? argv[1] : "/tmp", (int)getpid());
	shared_and_exclusive();
	the_lock_is_the_descriptions();
	a_wait_ends_when_the_holder_lets_go();
	unlink(path);
	return check_result("flock");
}
