/* Three threads that name themselves through the C library (plan K1.6), and
 * then sleep so that somebody can look: threadnames [seconds]. The names must
 * be in /proc and in the debugger's `threads`. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static unsigned seconds = 60;

static void *sleeper(void *unused) {
	(void)unused;
	sleep(seconds);
	return NULL;
}

int main(int argc, char **argv) {
	pthread_t a, b;
	if (argc > 1) {
		seconds = (unsigned)atoi(argv[1]);
	}
	if (pthread_create(&a, NULL, sleeper, NULL) != 0 || pthread_create(&b, NULL, sleeper, NULL) != 0 ||
	    pthread_setname_np(pthread_self(), "musl-main") != 0 ||
	    pthread_setname_np(a, "musl-reader") != 0 || pthread_setname_np(b, "musl-writer") != 0) {
		puts("names: FAILED");
		return 1;
	}
	puts("names: ready");
	fflush(stdout);
	pthread_join(a, NULL);
	pthread_join(b, NULL);
	return 0;
}
