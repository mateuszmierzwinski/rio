// SPDX-License-Identifier: MIT
//
// B5.8: whether every dynamic program and library in the root finds all it
// needs: resolve [directory...]. For each, musl's own loader is asked with
// `--list`, which loads it and everything behind it, relocates it, and ends
// without running it. Static; exits 0 when all resolve.
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define LOADER "/lib/ld-musl-riscv64.so.1"

static int tried;

/* list runs the loader on path, its answer shown only when it fails. */
static int list(const char *path)
{
	char said[4096] = "";
	int out[2], status = -1;
	long n, at = 0;
	pipe(out);
	pid_t child = fork();
	if (child == 0) {
		dup2(out[1], 1);
		dup2(out[1], 2);
		close(out[0]);
		execl(LOADER, LOADER, "--list", path, (char *)NULL);
		_exit(127);
	}
	close(out[1]);
	while ((n = read(out[0], said + at, sizeof said - 1 - (size_t)at)) > 0) {
		at += n;
	}
	close(out[0]);
	waitpid(child, &status, 0);
	if (status != 0) {
		printf("# %s", said);
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}

static int is_elf(const char *path)
{
	char magic[4] = "";
	int fd = open(path, O_RDONLY);
	long n = read(fd, magic, sizeof magic);
	close(fd);
	return n == 4 && memcmp(magic, "\177ELF", 4) == 0;
}

static void walk(const char *dir)
{
	DIR *d = opendir(dir);
	for (struct dirent *e; d != NULL && (e = readdir(d)) != NULL;) {
		char path[512];
		struct stat st;
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0 || lstat(path, &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			walk(path);
		} else if (S_ISREG(st.st_mode) && is_elf(path)) {
			tried++;
			check_rc(path, list(path), 0);
		}
	}
	if (d != NULL) {
		closedir(d);
	}
}

int main(int argc, char **argv)
{
	check_start();
	if (argc < 2) {
		walk("/usr/lib");
		walk("/usr/bin");
	}
	for (int i = 1; i < argc; i++) {
		walk(argv[i]);
	}
	check_that("something-was-there", tried > 0, tried);
	return check_result("resolve");
}
