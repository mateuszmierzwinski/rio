// SPDX-License-Identifier: MIT
//
// runall [directory [seconds]]: runs every program in a directory (default
// /t), one at a time and from inside it, each for at most some seconds
// (default 30), and says which ended well. "name ok|FAIL n": n is the exit
// status, minus the signal that ended it, or -1000 for one that ran out of
// time; one that took over two seconds is named with its time. Exits 0 when all were ok. Libraries (*.so) and directories
// are left alone.
#define _GNU_SOURCE
#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define TIMED_OUT (-1000)
#define SLOW_MS 2000

static long long now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

static int is_a_program(const struct dirent *e)
{
	size_t n = strlen(e->d_name);
	return e->d_type != DT_DIR && e->d_name[0] != '.' && !(n > 3 && strcmp(e->d_name + n - 3, ".so") == 0);
}

static int run(const char *name, int seconds)
{
	const struct timespec limit = {seconds, 0};
	sigset_t child, old;
	int status = 0, late;
	sigemptyset(&child);
	sigaddset(&child, SIGCHLD);
	sigprocmask(SIG_BLOCK, &child, &old);
	pid_t pid = fork();
	if (pid == 0) {
		char path[300];
		snprintf(path, sizeof path, "./%s", name);
		setpgid(0, 0);
		sigprocmask(SIG_SETMASK, &old, NULL);
		execl(path, path, (char *)NULL);
		_exit(127);
	}
	late = sigtimedwait(&child, NULL, &limit) != SIGCHLD;
	kill(late ? -pid : pid, late ? SIGKILL : 0);
	waitpid(pid, &status, 0);
	kill(-pid, SIGKILL); /* what it left running */
	if (late) {
		return TIMED_OUT;
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "/t";
	int seconds = argc > 2 ? atoi(argv[2]) : 30;
	struct dirent **names;
	check_start();
	mkdir("/tmp", 0777);
	chmod("/tmp", 01777);
	signal(SIGCHLD, SIG_DFL);
	if (chdir(dir) != 0) {
		perror(dir);
		return 2;
	}
	int n = scandir(".", &names, is_a_program, alphasort);
	for (int i = 0; i < n; i++) {
		long long began = now_ms();
		int ended = run(names[i]->d_name, seconds);
		if (now_ms() - began > SLOW_MS) {
			printf("# %s took %lld ms\n", names[i]->d_name, now_ms() - began);
		}
		check_that(names[i]->d_name, ended == 0, ended);
	}
	check_that("programs-found", n > 0, n);
	return check_result("runall");
}
