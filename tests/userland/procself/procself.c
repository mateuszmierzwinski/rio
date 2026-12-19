// SPDX-License-Identifier: MIT
//
// B4.1: the /proc files musl and Mesa read, checked the way they use them.
// Prints one "name=... ok|FAIL detail" line per check and exits 0 only when
// every check passed. Runs the same on Linux (the reference) and minikern.
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

static void report(const char *name, int ok, const char *detail)
{
	printf("%s %s %s\n", name, ok ? "ok" : "FAIL", detail);
	failures += !ok;
}

/* exe: an absolute link whose target is this program's ELF file. */
static void check_exe(void)
{
	char target[256] = {0};
	ssize_t n = readlink("/proc/self/exe", target, sizeof target - 1);
	report("exe-readlink", n > 0 && target[0] == '/', n > 0 ? target : "(none)");
	struct stat l, s;
	report("exe-lstat-is-link", lstat("/proc/self/exe", &l) == 0 && S_ISLNK(l.st_mode), "");
	report("exe-stat-is-file", stat("/proc/self/exe", &s) == 0 && S_ISREG(s.st_mode), "");
	char magic[4] = {0};
	int fd = open("/proc/self/exe", O_RDONLY);
	int got = fd >= 0 ? (int)read(fd, magic, 4) : -1;
	report("exe-open-is-elf", got == 4 && memcmp(magic, "\177ELF", 4) == 0, "");
	if (fd >= 0) {
		close(fd);
	}
}

/* fd_target is what /proc/self/fd/<fd> points at, "" when it is no link. */
static const char *fd_target(int fd)
{
	static char target[256];
	char link[64];
	snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
	ssize_t n = readlink(link, target, sizeof target - 1);
	target[n > 0 ? n : 0] = '\0';
	return target;
}

/* fd: each descriptor a link to what it is, and no others. realpath() and
 * ttyname() of a libc read these. */
static void check_fd(void)
{
	struct stat l, s;
	int ends[2], seen = 0, fd = open("/proc/self/../self/exe", O_RDONLY);
	char self[256] = {0}, same[256];
	report("fd-of-file", readlink("/proc/self/exe", self, sizeof self - 1) > 0 &&
	       strcmp(fd_target(fd), self) == 0, fd_target(fd));
	char link[64];
	snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
	report("fd-lstat-is-link", lstat(link, &l) == 0 && S_ISLNK(l.st_mode), "");
	report("fd-stat-is-file", stat(link, &s) == 0 && S_ISREG(s.st_mode), "");
	report("pipe", pipe(ends) == 0, "");
	snprintf(same, sizeof same, "%s", fd_target(ends[0]));
	report("fd-pipe-both-ends", strncmp(same, "pipe:[", 6) == 0 && strcmp(same, fd_target(ends[1])) == 0, same);
	DIR *d = opendir("/proc/self/fd");
	for (struct dirent *e = d != NULL ? readdir(d) : NULL; e != NULL; e = readdir(d)) {
		seen += e->d_name[0] != '.' && (atoi(e->d_name) == fd || atoi(e->d_name) == ends[0] ||
						atoi(e->d_name) == ends[1]);
	}
	report("fd-directory-lists-them", seen == 3, "");
	if (d != NULL) {
		closedir(d);
	}
	close(ends[0]);
	report("fd-closed-is-gone", fd_target(ends[0])[0] == '\0' && fd_target(200)[0] == '\0', "");
	report("fd-odd-names-refused", access("/proc/self/fd/03", F_OK) != 0 && access("/proc/self/fd/x", F_OK) != 0 &&
	       access("/proc/self/fd/99999999999", F_OK) != 0, "");
	close(ends[1]);
	close(fd);
}

/* first_line reads the first line of path into buf; 0 when it cannot. */
static int first_line(const char *path, char *buf, size_t cap)
{
	FILE *f = fopen(path, "r");
	if (f == NULL) {
		return 0;
	}
	int ok = fgets(buf, (int)cap, f) != NULL;
	fclose(f);
	buf[strcspn(buf, "\n")] = '\0';
	return ok;
}

/* formats: the first line of each file has Linux's shape. */
static void check_formats(void)
{
	char line[256];
	unsigned long kb = 0, start = 0, end = 0;
	char perms[5] = {0};
	int ok = first_line("/proc/meminfo", line, sizeof line) &&
		 sscanf(line, "MemTotal: %lu kB", &kb) == 1 && kb > 0;
	report("meminfo-memtotal", ok, line);
	ok = first_line("/proc/cpuinfo", line, sizeof line) && strncmp(line, "processor\t: ", 12) == 0;
	report("cpuinfo-processor", ok, line);
	ok = first_line("/proc/self/maps", line, sizeof line) &&
	     sscanf(line, "%lx-%lx %4s", &start, &end, perms) == 3 && end > start;
	report("maps-first-line", ok, line);
}

int main(void)
{
	check_exe();
	check_fd();
	check_formats();
	printf("procself: %s\n", failures == 0 ? "all ok" : "FAILED");
	return failures == 0 ? 0 : 1;
}
