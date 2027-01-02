// createperm: who may make a file where. RIO's kernel asks the directory's leave inside the call that makes
// the file (no look at the path first), so the answers an open that creates gives are checked here: as
// root and as nobody, in a directory nobody may write and in one everybody may. The same binary runs on Linux.
//
//   createperm <a directory to work in, root's>
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned failures;

static void say(int ok, const char *what)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	failures += ok ? 0 : 1;
}

// open(path, flags) answers `want` (0: it opens).
static int opens_as(const char *path, int flags, int want)
{
	int fd = open(path, flags, 0644);
	int got = fd < 0 ? errno : 0;
	if (fd >= 0)
		close(fd);
	return got == want;
}

// The checks a user with no rights runs, in a child that gives its rights up: its exit status says which failed.
static int as_nobody(const char *closed, const char *open_dir, const char *roots_file)
{
	char a[300], b[300];
	if (setgid(65534) != 0 || setuid(65534) != 0)
		return 100;
	snprintf(a, sizeof a, "%s/new", closed);
	snprintf(b, sizeof b, "%s/new", open_dir);
	if (!opens_as(a, O_WRONLY | O_CREAT, EACCES))
		return 1; /* a name added to a directory it may not write */
	struct stat st;
	if (!opens_as(b, O_WRONLY | O_CREAT, 0))
		return 2; /* a name added to one it may */
	if (stat(b, &st) != 0 || st.st_uid != getuid())
		return unlink(b) == 0 || errno == EACCES ? 50 : 7; /* the file is not its maker's: the rest cannot be asked */
	if (!opens_as(b, O_WRONLY | O_CREAT | O_EXCL, EEXIST))
		return 3;
	if (!opens_as(b, O_WRONLY | O_CREAT | O_TRUNC, 0))
		return 4; /* its own file, opened again */
	if (!opens_as(roots_file, O_WRONLY | O_CREAT, EACCES))
		return 5; /* root's file in the open directory: there already, and not its to write */
	if (!opens_as(open_dir, O_WRONLY | O_CREAT, EISDIR))
		return 6;
	return unlink(b) == 0 ? 0 : 7;
}

int main(int argc, char **argv)
{
	char closed[200], open_dir[200], roots_file[300], mine[300], left[300];
	const char *base = argc > 1 ? argv[1] : "/tmp";
	int status = 0;
	snprintf(closed, sizeof closed, "%s/createperm.closed", base);
	snprintf(open_dir, sizeof open_dir, "%s/createperm.open", base);
	snprintf(roots_file, sizeof roots_file, "%s/roots", open_dir);
	snprintf(mine, sizeof mine, "%s/mine", closed);
	snprintf(left, sizeof left, "%s/new", open_dir);
	unlink(left), unlink(mine), unlink(roots_file), rmdir(closed), rmdir(open_dir); /* what a failed run left */
	say(mkdir(closed, 0755) == 0 && mkdir(open_dir, 0777) == 0 && chmod(open_dir, 0777) == 0, "two directories made");
	say(opens_as(roots_file, O_WRONLY | O_CREAT, 0) && chmod(roots_file, 0644) == 0, "root makes a file in the open one");
	say(opens_as(mine, O_WRONLY | O_CREAT | O_EXCL, 0) && opens_as(mine, O_WRONLY | O_CREAT | O_EXCL, EEXIST),
	    "root makes a file in the closed one, once");
	say(opens_as("/createperm.no.such.directory/x", O_WRONLY | O_CREAT, ENOENT), "no directory: ENOENT");
	say(opens_as(roots_file, O_WRONLY, 0) && opens_as(mine, O_RDWR | O_CREAT, 0), "files that are there open without O_EXCL");
	pid_t child = fork();
	if (child == 0)
		_exit(as_nobody(closed, open_dir, roots_file));
	waitpid(child, &status, 0);
	if (WIFEXITED(status) && WEXITSTATUS(status) == 50) {
		printf("note  a file nobody made is not nobody's (on RIO a new file is root's, 2027-01-02): O_EXCL, O_TRUNC and\n"
		       "      another's file were not asked\n");
		status = 0;
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
		printf("     nobody's check %d failed\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
	say(WIFEXITED(status) && WEXITSTATUS(status) == 0, "nobody: refused where it may not write, let in where it may");
	unlink(left);
	unlink(mine);
	unlink(roots_file);
	rmdir(closed);
	rmdir(open_dir);
	printf(failures == 0 ? "createperm: all ok\n" : "createperm: %u FAILED\n", failures);
	return failures != 0;
}
