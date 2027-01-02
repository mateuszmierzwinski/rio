// cloexec: the close-on-exec bit of a descriptor, set and read by fcntl (on RIO without the kernel lock,
// under the process's own: kernel/uspace.c) and honoured by exec. The same binary runs on Linux.
//
//   cloexec            the test
//   cloexec kept N M   (itself, after the exec) descriptor N must be open, M must not
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned failures;

static void say(int ok, const char *what)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	failures += ok ? 0 : 1;
}

// Two threads set and clear the bit of their own descriptors a hundred thousand times each: the bits share words.
static void *flip(void *arg)
{
	int fd = *(int *)arg;
	for (int i = 0; i < 100000; i++) {
		fcntl(fd, F_SETFD, i & 1 ? FD_CLOEXEC : 0);
	}
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	return NULL;
}

int main(int argc, char **argv)
{
	if (argc == 4 && strcmp(argv[1], "kept") == 0) {
		int open_one = fcntl(atoi(argv[2]), F_GETFD), closed_one = fcntl(atoi(argv[3]), F_GETFD);
		return open_one == 0 && closed_one == -1 && errno == EBADF ? 0 : 1;
	}
	int a = open("/proc/self/exe", O_RDONLY), b = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
	int c = open("/proc/self/exe", O_RDONLY), d = open("/proc/self/exe", O_RDONLY), status = 0;
	pthread_t t1, t2;
	char n1[16], n2[16];
	say(a >= 0 && b >= 0 && fcntl(a, F_GETFD) == 0 && fcntl(b, F_GETFD) == FD_CLOEXEC, "a plain open has no bit, an O_CLOEXEC one has it");
	say(fcntl(a, F_SETFD, FD_CLOEXEC) == 0 && fcntl(a, F_GETFD) == FD_CLOEXEC, "set and read back");
	say(fcntl(a, F_SETFD, 0) == 0 && fcntl(a, F_GETFD) == 0 && fcntl(b, F_GETFD) == FD_CLOEXEC, "cleared, and the neighbour's kept");
	say(fcntl(999, F_GETFD) == -1 && errno == EBADF && fcntl(999, F_SETFD, FD_CLOEXEC) == -1 && errno == EBADF &&
	    fcntl(-1, F_GETFD) == -1 && errno == EBADF, "a descriptor that is not open: EBADF");
	pthread_create(&t1, NULL, flip, &c);
	pthread_create(&t2, NULL, flip, &d);
	pthread_join(t1, NULL);
	pthread_join(t2, NULL);
	say(fcntl(c, F_GETFD) == FD_CLOEXEC && fcntl(d, F_GETFD) == FD_CLOEXEC && fcntl(a, F_GETFD) == 0 && fcntl(b, F_GETFD) == FD_CLOEXEC,
	    "two threads flipping neighbouring bits lose none");
	snprintf(n1, sizeof n1, "%d", a);
	snprintf(n2, sizeof n2, "%d", b);
	pid_t child = fork();
	if (child == 0) {
		execl("/proc/self/exe", "cloexec", "kept", n1, n2, (char *)NULL);
		_exit(9);
	}
	waitpid(child, &status, 0);
	say(WIFEXITED(status) && WEXITSTATUS(status) == 0, "after exec the plain one is open and the marked one is not");
	printf(failures == 0 ? "cloexec: all ok\n" : "cloexec: %u FAILED\n", failures);
	return failures != 0;
}
