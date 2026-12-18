// SPDX-License-Identifier: MIT
//
// B0.2/B2: what musl's threads need from a kernel, in one small program.
// Four threads each add 100000 to a shared counter under a mutex (futex
// waits and wakes under contention), keep a per-thread total in
// thread-local storage (the thread pointer clone sets), and the main thread
// waits on a condition variable until all have finished, then joins them.
// Prints the totals and exits 0 only when every one is right.
#include <pthread.h>
#include <stdio.h>

#define THREADS 4
#define ROUNDS 100000

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t all_done = PTHREAD_COND_INITIALIZER;
static long counter;
static int finished;
static _Thread_local long mine;

static void *work(void *arg)
{
	long *out = arg;
	for (int i = 0; i < ROUNDS; i++) {
		pthread_mutex_lock(&lock);
		counter++;
		pthread_mutex_unlock(&lock);
		mine++;
	}
	*out = mine;
	pthread_mutex_lock(&lock);
	finished++;
	pthread_cond_signal(&all_done);
	pthread_mutex_unlock(&lock);
	return NULL;
}

int main(void)
{
	pthread_t t[THREADS];
	long totals[THREADS] = {0};
	for (int i = 0; i < THREADS; i++) {
		if (pthread_create(&t[i], NULL, work, &totals[i]) != 0) {
			printf("pthread_create failed\n");
			return 1;
		}
	}
	pthread_mutex_lock(&lock);
	while (finished < THREADS) {
		pthread_cond_wait(&all_done, &lock);
	}
	pthread_mutex_unlock(&lock);
	int ok = counter == (long)THREADS * ROUNDS;
	for (int i = 0; i < THREADS; i++) {
		pthread_join(t[i], NULL);
		ok = ok && totals[i] == ROUNDS;
	}
	printf("pthread: counter %ld, per-thread %ld %ld %ld %ld: %s\n", counter, totals[0],
	       totals[1], totals[2], totals[3], ok ? "ok" : "WRONG");
	return ok ? 0 : 1;
}
