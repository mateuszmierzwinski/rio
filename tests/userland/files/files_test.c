// SPDX-License-Identifier: MIT
//
// B2.6: the file calls a libc, a loader and Mesa's shader cache rely on:
// what openat's flags mean, what stat and statx say, directories, links,
// descriptors and pipes. Works in a directory of its own under /tmp.
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define DIR_PATH "/tmp/files-test"

static int dir; /* DIR_PATH, open */

static long closed(long fd)
{
	if (fd >= 0) {
		close((int)fd);
		return 0;
	}
	return -errno;
}

static long size_of(const char *name)
{
	struct stat st;
	return fstatat(dir, name, &st, 0) == 0 ? (long)st.st_size : -errno;
}

static void put_file(const char *name, const char *text)
{
	int fd = openat(dir, name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	write(fd, text, strlen(text));
	close(fd);
}

/* reads says whether the whole of name is text. */
static int reads(const char *name, const char *text)
{
	char buf[256] = {0};
	int fd = openat(dir, name, O_RDONLY);
	ssize_t n = read(fd, buf, sizeof buf - 1);
	close(fd);
	return n == (ssize_t)strlen(text) && strcmp(buf, text) == 0;
}

static void check_open(void)
{
	check_rc("open-missing", closed(openat(dir, "none", O_RDONLY)), -ENOENT);
	check_rc("creat-excl", closed(openat(dir, "a", O_RDWR | O_CREAT | O_EXCL, 0640)), 0);
	check_rc("creat-excl-again", closed(openat(dir, "a", O_RDWR | O_CREAT | O_EXCL, 0640)), -EEXIST);
	put_file("a", "hello");
	check_rc("creat-keeps-without-trunc", (closed(openat(dir, "a", O_WRONLY | O_CREAT, 0644)), size_of("a")), 5);
	check_rc("trunc", (closed(openat(dir, "a", O_WRONLY | O_TRUNC)), size_of("a")), 0);
	put_file("a", "hello");
	int fd = openat(dir, "a", O_WRONLY | O_APPEND);
	lseek(fd, 0, SEEK_SET);
	write(fd, " you", 4);
	close(fd);
	check_that("append-goes-to-the-end", reads("a", "hello you"), 0);
	check_rc("open-directory-flag", closed(openat(dir, "a", O_RDONLY | O_DIRECTORY)), -ENOTDIR);
	check_rc("open-through-a-file", closed(openat(dir, "a/b", O_RDONLY)), -ENOTDIR);
	check_rc("write-a-directory", closed(openat(dir, ".", O_WRONLY)), -EISDIR);
	check_rc("open-empty-name", closed(openat(dir, "", O_RDONLY)), -ENOENT);
	check_rc("open-bad-dirfd", closed(openat(999, "a", O_RDONLY)), -EBADF);
	check_rc("open-absolute-ignores-dirfd", closed(openat(999, DIR_PATH "/a", O_RDONLY)), 0);
	fd = openat(dir, "a", O_RDONLY);
	check_rc("openat-of-a-file-fd", closed(openat(fd, "b", O_RDONLY)), -ENOTDIR);
	check_rc("write-to-a-reader", write(fd, "x", 1), -EBADF);
	close(fd);
	fd = openat(dir, "a", O_WRONLY);
	char c;
	check_rc("read-from-a-writer", read(fd, &c, 1), -EBADF);
	close(fd);
	char longname[300];
	memset(longname, 'n', sizeof longname - 1);
	longname[sizeof longname - 1] = '\0';
	check_rc("open-name-too-long", closed(openat(dir, longname, O_RDONLY)), -ENAMETOOLONG);
	fd = open(DIR_PATH, O_PATH | O_DIRECTORY);
	check_rc("o-path-as-dirfd", closed(openat(fd, "a", O_RDONLY)), 0);
	check_rc("o-path-does-not-read", read(fd, &c, 1), -EBADF);
	close(fd);
}

static void check_offsets(void)
{
	char buf[16] = {0};
	int fd = openat(dir, "off", O_RDWR | O_CREAT | O_TRUNC, 0644), twin;
	write(fd, "0123456789", 10);
	check_rc("lseek-set", lseek(fd, 3, SEEK_SET), 3);
	check_rc("read-moves-on", read(fd, buf, 2) == 2 && memcmp(buf, "34", 2) == 0 ? lseek(fd, 0, SEEK_CUR) : -1, 5);
	check_rc("lseek-end", lseek(fd, -1, SEEK_END), 9);
	check_rc("lseek-negative", lseek(fd, -1, SEEK_SET), -EINVAL);
	check_rc("pread-stays", pread(fd, buf, 3, 1) == 3 && memcmp(buf, "123", 3) == 0 ? lseek(fd, 0, SEEK_CUR) : -1, 9);
	check_rc("pwrite", pwrite(fd, "AB", 2, 2), 2);
	twin = dup(fd);
	lseek(twin, 1, SEEK_SET);
	check_rc("dup-shares-the-offset", lseek(fd, 0, SEEK_CUR), 1);
	close(twin);
	struct iovec v[2] = {{buf, 2}, {buf + 8, 3}};
	lseek(fd, 0, SEEK_SET);
	check_rc("readv", readv(fd, v, 2), 5);
	check_that("readv-scatters", memcmp(buf, "01", 2) == 0 && memcmp(buf + 8, "AB4", 3) == 0, 0);
	check_rc("read-at-the-end", (lseek(fd, 0, SEEK_END), read(fd, buf, 4)), 0);
	lseek(fd, 20, SEEK_SET);
	write(fd, "z", 1);
	check_rc("write-past-the-end-grows", size_of("off"), 21);
	pread(fd, buf, 4, 12);
	check_that("the-gap-is-zero", memcmp(buf, "\0\0\0\0", 4) == 0, buf[0]);
	check_rc("ftruncate-shrinks", ftruncate(fd, 4) == 0 ? size_of("off") : -1, 4);
	check_rc("ftruncate-grows", ftruncate(fd, 8) == 0 ? size_of("off") : -1, 8);
	pread(fd, buf, 4, 4);
	check_that("grown-part-is-zero", memcmp(buf, "\0\0\0\0", 4) == 0, buf[0]);
	close(fd);
	fd = openat(dir, "off", O_RDONLY);
	check_rc("ftruncate-a-reader", ftruncate(fd, 0), -EINVAL);
	check_rc("pread-negative", pread(fd, buf, 1, -1), -EINVAL);
	close(fd);
}

static void check_stat(void)
{
	struct stat st, again;
	struct statx sx;
	int fd = openat(dir, "s", O_RDWR | O_CREAT | O_TRUNC, 0640);
	write(fd, "12345", 5);
	check_rc("fstat", fstat(fd, &st), 0);
	check_that("stat-regular", S_ISREG(st.st_mode) && (st.st_mode & 0777) == 0640, st.st_mode);
	check_that("stat-size-links", st.st_size == 5 && st.st_nlink == 1 && st.st_ino != 0, st.st_size);
	check_that("stat-blksize", st.st_blksize >= 512, st.st_blksize);
	check_that("stat-owner", st.st_uid == geteuid() && st.st_gid == getegid(), st.st_uid);
	check_rc("newfstatat", fstatat(dir, "s", &again, 0), 0);
	check_that("stat-agrees-with-fstat", again.st_ino == st.st_ino && again.st_dev == st.st_dev && again.st_mode == st.st_mode && again.st_size == 5, (long)again.st_ino);
	check_that("stat-mtime-is-now", llabs((long long)st.st_mtime - time(NULL)) < 100, st.st_mtime);
	check_rc("fstatat-empty-path", fstatat(fd, "", &again, AT_EMPTY_PATH), 0);
	check_rc("fstatat-empty-without-flag", fstatat(fd, "", &again, 0), -ENOENT);
	check_rc("stat-directory", fstatat(dir, ".", &st, 0) == 0 ? S_ISDIR(st.st_mode) : -1, 1);
	check_rc("stat-missing", fstatat(dir, "none", &st, 0), -ENOENT);
	check_rc("stat-bad-flag", fstatat(dir, "s", &st, 0x8000000), -EINVAL);
	check_rc("statx", statx(dir, "s", 0, STATX_BASIC_STATS, &sx), 0);
	check_that("statx-agrees", (sx.stx_mask & STATX_BASIC_STATS) == STATX_BASIC_STATS && sx.stx_size == 5 && sx.stx_ino == again.st_ino && sx.stx_nlink == 1 && sx.stx_mode == again.st_mode, sx.stx_size);
	check_rc("statx-of-a-descriptor", statx(fd, "", AT_EMPTY_PATH, STATX_SIZE, &sx) == 0 ? (long)sx.stx_size : -1, 5);
	check_rc("statx-missing", statx(dir, "none", 0, STATX_SIZE, &sx), -ENOENT);
	check_rc("fchmod", fchmod(fd, 0600) == 0 && fstat(fd, &st) == 0 ? (long)(st.st_mode & 0777) : -1, 0600);
	struct timespec ts[2] = {{1000, 0}, {2000, 0}};
	check_rc("utimensat", utimensat(dir, "s", ts, 0) == 0 && fstatat(dir, "s", &st, 0) == 0 ? st.st_mtime : -1, 2000);
	check_rc("futimens", futimens(fd, ts) == 0 && fstat(fd, &st) == 0 ? st.st_mtime : -1, 2000);
	close(fd);
}

static void check_links(void)
{
	char buf[64] = {0};
	struct stat st;
	put_file("target", "T");
	check_rc("symlinkat", symlinkat("target", dir, "sym"), 0);
	check_rc("readlinkat", readlinkat(dir, "sym", buf, sizeof buf), 6);
	check_that("readlinkat-text", memcmp(buf, "target", 6) == 0, 0);
	check_rc("readlinkat-cuts", readlinkat(dir, "sym", buf, 3), 3);
	check_rc("readlinkat-of-a-file", readlinkat(dir, "target", buf, sizeof buf), -EINVAL);
	check_rc("readlinkat-no-room", syscall(SYS_readlinkat, dir, "sym", buf, 0), -EINVAL); /* musl hides it */
	check_rc("lstat-is-the-link", fstatat(dir, "sym", &st, AT_SYMLINK_NOFOLLOW) == 0 ? S_ISLNK(st.st_mode) : -1, 1);
	check_rc("stat-follows", fstatat(dir, "sym", &st, 0) == 0 ? S_ISREG(st.st_mode) : -1, 1);
	check_rc("open-nofollow", closed(openat(dir, "sym", O_RDONLY | O_NOFOLLOW)), -ELOOP);
	symlinkat("round", dir, "round");
	check_rc("open-a-loop", closed(openat(dir, "round", O_RDONLY)), -ELOOP);
	symlinkat("nowhere", dir, "dangling");
	check_rc("open-dangling", closed(openat(dir, "dangling", O_RDONLY)), -ENOENT);
	check_rc("excl-does-not-follow", closed(openat(dir, "dangling", O_WRONLY | O_CREAT | O_EXCL, 0600)), -EEXIST);
	check_rc("linkat", linkat(dir, "target", dir, "hard", 0), 0);
	check_rc("linkat-counts", fstatat(dir, "target", &st, 0) == 0 ? (long)st.st_nlink : -1, 2);
	check_rc("linkat-existing", linkat(dir, "target", dir, "hard", 0), -EEXIST);
	check_rc("renameat", renameat(dir, "hard", dir, "moved"), 0);
	check_rc("rename-took-the-old-name", size_of("hard"), -ENOENT);
	check_rc("rename-missing", renameat(dir, "none", dir, "x"), -ENOENT);
	put_file("over", "long text");
	check_rc("rename-replaces", renameat(dir, "over", dir, "target") == 0 ? size_of("target") : -1, 9);
	check_rc("rename-noreplace", renameat2(dir, "moved", dir, "target", RENAME_NOREPLACE), -EEXIST);
}

static void check_access(void)
{
	put_file("plain", "p");
	check_rc("access-exists", faccessat(dir, "plain", F_OK, 0), 0);
	check_rc("access-read-write", faccessat(dir, "plain", R_OK | W_OK, 0), 0);
	check_rc("access-execute", faccessat(dir, "plain", X_OK, 0), -EACCES);
	check_rc("access-missing", faccessat(dir, "none", F_OK, 0), -ENOENT);
	check_rc("access-bad-mode", syscall(SYS_faccessat, dir, "plain", 64, 0), -EINVAL);
	check_rc("access-effective", faccessat(dir, "plain", R_OK, AT_EACCESS), 0);
}

/* read_as_other is how many of access, faccessat and open disagree with
 * `allowed`, for uid 1000 with the file's group among its supplementary
 * groups or with none. A plain user stays itself, and owns the file. */
static int read_as_other(int with_group, int allowed)
{
	int status = -1;
	pid_t child = fork();
	if (child == 0) {
		gid_t group = 0;
		int wrong = 0, root = geteuid() == 0;
		if (root) {
			wrong += setgroups(with_group, &group) != 0 || setgid(1000) != 0 || setuid(1000) != 0;
		}
		allowed |= !root;
		wrong += (syscall(SYS_faccessat, dir, "plain", R_OK) == 0) != allowed;
		wrong += (faccessat(dir, "plain", R_OK, AT_EACCESS) == 0) != allowed;
		wrong += closed(openat(dir, "plain", O_RDONLY)) != (allowed ? 0 : -EACCES);
		_exit(wrong);
	}
	waitpid(child, &status, 0);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Another user is judged by the mode, not by the file being there. Needs
 * root to become one, so a plain user's run shows only its own access. */
static void check_other_user(void)
{
	put_file("plain", "p");
	fchmodat(dir, "plain", 0640, 0);
	check_rc("access-of-another-user", read_as_other(0, 0), 0);
	check_rc("access-by-supplementary-group", read_as_other(1, 1), 0);
	fchmodat(dir, "plain", 0604, 0);
	check_rc("access-kept-from-a-group", read_as_other(1, 0), 0);
	check_rc("access-left-to-the-others", read_as_other(0, 1), 0);
}

/* The fchmodat system call has three arguments: what a fourth register
 * holds is not flags. minikern read it as flags and refused a chmod on a
 * new folder whenever that register was not zero (2026-12-30). */
static void check_chmod_ignores_a_fourth_register(void)
{
	struct stat st;
	mkdirat(dir, "moded", 0755);
	check_rc("chmod-with-a-stray-fourth-register", (int)syscall(SYS_fchmodat, dir, "moded", 0750, 0x5a5a5a5aL), 0);
	check_rc("chmod-took-on-a-folder", fstatat(dir, "moded", &st, 0) == 0 && (st.st_mode & 0777) == 0750 ? 0 : -1, 0);
	unlinkat(dir, "moded", AT_REMOVEDIR);
}

/* fstatfs answers for an open folder as statfs does for its path. */
static void check_fstatfs(void)
{
	struct statfs by_fd = {0}, by_path = {0};
	check_rc("fstatfs-of-a-folder", fstatfs(dir, &by_fd), 0);
	check_rc("statfs-of-the-root", statfs("/", &by_path), 0);
	check_rc("fstatfs-says-a-block-size", by_fd.f_bsize != 0 && by_fd.f_blocks != 0 ? 0 : -1, 0);
	check_rc("fstatfs-of-no-descriptor", fstatfs(-1, &by_fd) == -1 ? 0 : -1, 0);
}

static void check_directories(void)
{
	int names = 0, dots = 0, types = 0;
	struct dirent *e;
	check_rc("mkdirat", mkdirat(dir, "sub", 0750), 0);
	struct stat st;
	check_rc("mkdirat-mode", fstatat(dir, "sub", &st, 0) == 0 ? (long)(st.st_mode & 0777) : -1, 0750);
	check_rc("mkdirat-no-parent", mkdirat(dir, "none/sub", 0750), -ENOENT);
	check_rc("mkdirat-in-a-file", mkdirat(dir, "a/sub", 0750), -ENOTDIR);
	check_rc("mkdirat-again", mkdirat(dir, "sub", 0750), -EEXIST);
	int sub = openat(dir, "sub", O_RDONLY | O_DIRECTORY);
	for (int i = 0; i < 100; i++) {
		char name[32];
		snprintf(name, sizeof name, "entry-%03d", i);
		close(openat(sub, name, O_WRONLY | O_CREAT, 0600));
	}
	DIR *d = fdopendir(sub);
	while ((e = readdir(d)) != NULL) {
		names += strncmp(e->d_name, "entry-", 6) == 0;
		dots += strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0;
		types += e->d_type == DT_REG;
	}
	check_rc("getdents-names", names, 100);
	check_rc("getdents-dots", dots, 2);
	check_rc("getdents-types", types, 100);
	rewinddir(d);
	check_that("rewinddir", readdir(d) != NULL, 0);
	for (int i = 0; i < 40; i++) {
		e = readdir(d);
	}
	long at = telldir(d);
	char next[32];
	strcpy(next, (e = readdir(d)) != NULL ? e->d_name : "");
	for (int i = 0; i < 30; i++) {
		readdir(d);
	}
	seekdir(d, at);
	e = readdir(d);
	check_that("seekdir", e != NULL && next[0] != 0 && strcmp(e->d_name, next) == 0, at);
	char tiny[8];
	rewinddir(d);
	check_rc("getdents-no-room", syscall(SYS_getdents64, dirfd(d), tiny, sizeof tiny), -EINVAL);
	check_rc("unlink-a-directory", unlinkat(dir, "sub", 0), -EISDIR);
	check_rc("rmdir-not-empty", unlinkat(dir, "sub", AT_REMOVEDIR), -ENOTEMPTY);
	check_rc("rmdir-a-file", unlinkat(dir, "plain", AT_REMOVEDIR), -ENOTDIR);
	for (int i = 0; i < 100; i++) {
		char name[32];
		snprintf(name, sizeof name, "entry-%03d", i);
		unlinkat(dirfd(d), name, 0);
	}
	closedir(d);
	check_rc("rmdir", unlinkat(dir, "sub", AT_REMOVEDIR), 0);
	int fd = openat(dir, "plain", O_RDONLY);
	check_rc("getdents-of-a-file", syscall(SYS_getdents64, fd, tiny, sizeof tiny), -ENOTDIR);
	check_rc("unlink-while-open", unlinkat(dir, "plain", 0), 0);
	check_rc("unlinked-still-reads", read(fd, tiny, 1), 1);
	close(fd);
}

static void check_cwd(void)
{
	char buf[256];
	check_rc("chdir", chdir(DIR_PATH), 0);
	check_that("getcwd", getcwd(buf, sizeof buf) != NULL && strcmp(buf, DIR_PATH) == 0, 0);
	check_rc("relative-to-cwd", closed(open("a", O_RDONLY)), 0);
	check_rc("chdir-up", chdir(".."), 0);
	check_rc("fchdir", fchdir(dir), 0);
	check_that("fchdir-moved", getcwd(buf, sizeof buf) != NULL && strcmp(buf, DIR_PATH) == 0, 0);
	check_rc("getcwd-no-room", syscall(SYS_getcwd, buf, 3), -ERANGE);
	check_rc("chdir-to-a-file", chdir("a"), -ENOTDIR);
	chdir("/");
}

static void check_descriptors(void)
{
	int p[2], fd = openat(dir, "a", O_RDWR | O_CLOEXEC), twin;
	check_rc("getfd-cloexec", fcntl(fd, F_GETFD), FD_CLOEXEC);
	check_rc("getfl", fcntl(fd, F_GETFL) & (O_ACCMODE | O_NONBLOCK | O_APPEND), O_RDWR);
	twin = fcntl(fd, F_DUPFD, 50);
	check_that("dupfd-from-50", twin >= 50 && fcntl(twin, F_GETFD) == 0, twin);
	close(twin);
	twin = fcntl(fd, F_DUPFD_CLOEXEC, 60);
	check_that("dupfd-cloexec", twin >= 60 && fcntl(twin, F_GETFD) == FD_CLOEXEC, twin);
	check_rc("dup3-same", dup3(fd, fd, 0), -EINVAL);
	check_rc("dup3-onto", dup3(fd, twin, O_CLOEXEC), twin);
	check_rc("dup3-bad-flag", dup3(fd, twin, O_APPEND), -EINVAL);
	check_rc("dup3-closed", dup3(998, twin, 0), -EBADF);
	close(twin);
	check_rc("setfl-append", fcntl(fd, F_SETFL, O_APPEND) == 0 ? fcntl(fd, F_GETFL) & (O_ACCMODE | O_APPEND) : -1, O_RDWR | O_APPEND);
	check_rc("fcntl-unknown", fcntl(fd, 9999), -EINVAL);
	check_rc("fcntl-closed", fcntl(998, F_GETFD), -EBADF);
	close(fd);
	check_rc("close-twice", close(fd), -EBADF);
	check_rc("pipe2", pipe2(p, O_NONBLOCK | O_CLOEXEC), 0);
	char c;
	check_rc("pipe2-nonblock", read(p[0], &c, 1), -EAGAIN);
	check_rc("pipe2-cloexec", fcntl(p[1], F_GETFD), FD_CLOEXEC);
	check_rc("pipe-lseek", lseek(p[0], 0, SEEK_CUR), -ESPIPE);
	struct stat st;
	check_rc("pipe-is-a-fifo", fstat(p[0], &st) == 0 ? S_ISFIFO(st.st_mode) : -1, 1);
	long put = 0, n;
	char block[4096] = {0};
	while ((n = write(p[1], block, sizeof block)) > 0) {
		put += n;
	}
	check_that("pipe-fills", n == -1 && errno == EAGAIN && put >= 4096, put);
	close(p[0]);
	signal(SIGPIPE, SIG_IGN);
	check_rc("pipe-no-reader", write(p[1], "x", 1), -EPIPE);
	close(p[1]);
	check_rc("pipe2-bad-flag", pipe2(p, O_TRUNC), -EINVAL);
}

static void check_umask(void)
{
	struct stat st;
	mode_t old = umask(027);
	close(openat(dir, "masked", O_WRONLY | O_CREAT, 0666));
	check_rc("umask", fstatat(dir, "masked", &st, 0) == 0 ? (long)(st.st_mode & 0777) : -1, 0640);
	check_rc("umask-says-the-old", umask(old), 027);
}

static void clear_away(void)
{
	static const char *const names[] = {"a", "off", "s", "sym", "target", "round", "dangling", "moved", "over", "plain", "masked", "hard"};
	for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
		unlinkat(dir, names[i], 0);
	}
	unlinkat(dir, "sub", AT_REMOVEDIR);
}

/* A file mapped MAP_SHARED and read-only, as xkbcommon maps its rules and
 * fontconfig its caches: the file's bytes, and never writable when the
 * descriptor was opened read-only (EACCES, as Linux). */
static void check_shared_read_only_map(void)
{
	int fd;
	char *p;

	put_file("mapped", "keyboard rules");
	fd = openat(dir, "mapped", O_RDONLY);
	p = mmap(NULL, 14, PROT_READ, MAP_SHARED, fd, 0);
	check_that("maps-shared-read-only", p != MAP_FAILED, p == MAP_FAILED ? -errno : 0);
	if (p == MAP_FAILED) {
		close(fd);
		return;
	}
	check_rc("reads-the-file", memcmp(p, "keyboard rules", 14), 0);
	check_rc("never-writable", mprotect(p, 14, PROT_READ | PROT_WRITE), -EACCES);
	check_rc("still-readable", mprotect(p, 14, PROT_READ), 0);
	munmap(p, 14);
	close(fd);
	unlinkat(dir, "mapped", 0);
}

int main(void)
{
	check_start();
	mkdir("/tmp", 0777);
	mkdir(DIR_PATH, 0755);
	dir = open(DIR_PATH, O_RDONLY | O_DIRECTORY);
	clear_away();
	check_open();
	check_offsets();
	check_stat();
	check_links();
	check_access();
	check_other_user();
	check_chmod_ignores_a_fourth_register();
	check_fstatfs();
	check_directories();
	check_cwd();
	check_descriptors();
	check_umask();
	check_shared_read_only_map();
	clear_away();
	close(dir);
	check_rc("leaves-nothing-behind", rmdir(DIR_PATH), 0);
	return check_result("files");
}
