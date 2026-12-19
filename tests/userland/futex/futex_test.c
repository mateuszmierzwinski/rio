// SPDX-License-Identifier: MIT
//
// B2.1/B2.2: the futex and thread-id contract a libc builds on, asked of the
// kernel directly. One "name ok|FAIL detail" line per check; exits 0 only
// when all passed. The same static binary runs on Linux, the reference.
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define WAITERS 4
#define CHURN 500
#define MS 1000000L

static int failures;
static atomic_int word, other, asleep, awake;

static void report(const char *name, int ok, long detail)
{
	printf("%s %s %ld\n", name, ok ? "ok" : "FAIL", detail);
	failures += !ok;
}

/* ftx is the system call, with its error as a negative number. */
static long ftx(void *addr, int op, unsigned val, const void *arg4, void *addr2, unsigned val3)
{
	long rc = syscall(SYS_futex, addr, op, val, arg4, addr2, val3);
	return rc == -1 ? -errno : rc;
}

static long now_ms(clockid_t clock)
{
	struct timespec t;
	clock_gettime(clock, &t);
	return t.tv_sec * 1000 + t.tv_nsec / MS;
}

static struct timespec in_ms(clockid_t clock, long ms)
{
	long at = now_ms(clock) + ms;
	return (struct timespec){at / 1000, at % 1000 * MS};
}

/* A wait that nobody wakes ends at its time, says so, and not early. */
static void check_timeout(const char *name, int op, const struct timespec *ts)
{
	long t0 = now_ms(CLOCK_MONOTONIC);
	long rc = ftx(&word, op, 0, ts, NULL, FUTEX_BITSET_MATCH_ANY);
	long took = now_ms(CLOCK_MONOTONIC) - t0;
	report(name, rc == -ETIMEDOUT && took >= 48 && took < 1000, rc == -ETIMEDOUT ? took : rc);
}

static void check_timeouts(void)
{
	struct timespec rel = {0, 50 * MS}, past = {1, 0}, bad = {0, 1000 * MS}, neg = {-1, 0};
	struct timespec mono = in_ms(CLOCK_MONOTONIC, 50), real;
	check_timeout("wait-relative", FUTEX_WAIT_PRIVATE, &rel);
	check_timeout("wait-relative-shared", FUTEX_WAIT, &rel);
	mono = in_ms(CLOCK_MONOTONIC, 50);
	check_timeout("wait-bitset-monotonic", FUTEX_WAIT_BITSET_PRIVATE, &mono);
	real = in_ms(CLOCK_REALTIME, 50);
	check_timeout("wait-bitset-realtime", FUTEX_WAIT_BITSET_PRIVATE | FUTEX_CLOCK_REALTIME, &real);
	long rc = ftx(&word, FUTEX_WAIT_BITSET_PRIVATE, 0, &past, NULL, 1);
	report("wait-past-deadline", rc == -ETIMEDOUT, rc);
	rc = ftx(&word, FUTEX_WAIT_PRIVATE, 0, &bad, NULL, 0);
	report("wait-bad-nanoseconds", rc == -EINVAL, rc);
	rc = ftx(&word, FUTEX_WAIT_PRIVATE, 0, &neg, NULL, 0);
	report("wait-negative-time", rc == -EINVAL, rc);
}

static void check_refusals(void)
{
	long rc = ftx(&word, FUTEX_WAIT_PRIVATE, 7, NULL, NULL, 0);
	report("wait-value-changed", rc == -EAGAIN, rc);
	rc = ftx((char *)&word + 1, FUTEX_WAIT_PRIVATE, 0, NULL, NULL, 0);
	report("wait-misaligned", rc == -EINVAL, rc);
	rc = ftx((void *)16, FUTEX_WAIT_PRIVATE, 0, NULL, NULL, 0);
	report("wait-unmapped", rc == -EFAULT, rc);
	rc = ftx(&word, FUTEX_WAIT_BITSET_PRIVATE, 0, NULL, NULL, 0);
	report("wait-empty-bitset", rc == -EINVAL, rc);
	rc = ftx(&word, 99, 0, NULL, NULL, 0);
	report("unknown-command", rc == -ENOSYS, rc);
	rc = ftx(&word, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0);
	report("wake-nobody", rc == 0, rc);
	rc = ftx(&word, FUTEX_CMP_REQUEUE_PRIVATE, 1, (void *)1, &other, 9);
	report("cmp-requeue-changed", rc == -EAGAIN, rc);
	rc = ftx(&word, FUTEX_REQUEUE_PRIVATE, 1, (void *)(long)INT_MIN, &other, 0);
	report("requeue-negative", rc == -EINVAL, rc);
}

/* waiter sleeps on `word` with its own bit until it is woken for real. */
static void *waiter(void *arg)
{
	unsigned bit = 1u << (long)arg;
	asleep++;
	while (ftx(&word, FUTEX_WAIT_BITSET_PRIVATE, 0, NULL, NULL, bit) != 0) {
	}
	awake++;
	return NULL;
}

/* settle waits (at most 2 s) for a count, then a little for the sleepers. */
static int settle(atomic_int *count, int want)
{
	for (int i = 0; i < 200 && *count < want; i++) {
		usleep(10000);
	}
	usleep(50000);
	return *count == want;
}

static void start_waiters(pthread_t *t)
{
	asleep = awake = word = other = 0;
	for (long i = 0; i < WAITERS; i++) {
		pthread_create(&t[i], NULL, waiter, (void *)i);
	}
	report("waiters-asleep", settle(&asleep, WAITERS), asleep);
}

static void check_bitset_wake(void)
{
	pthread_t t[WAITERS];
	start_waiters(t);
	long rc = ftx(&word, FUTEX_WAKE_BITSET_PRIVATE, INT_MAX, NULL, NULL, 0x5);
	report("wake-bitset-two", rc == 2 && settle(&awake, 2), rc);
	rc = ftx(&word, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
	report("wake-the-rest", rc == 2, rc);
	for (int i = 0; i < WAITERS; i++) {
		pthread_join(t[i], NULL);
	}
}

/* One waiter woken, two moved, one left where it was: each word then wakes
 * exactly its own. */
static void check_requeue(void)
{
	pthread_t t[WAITERS];
	start_waiters(t);
	long rc = ftx(&word, FUTEX_CMP_REQUEUE_PRIVATE, 1, (void *)2, &other, 0);
	report("requeue-total", rc == 3 && settle(&awake, 1), rc);
	rc = ftx(&other, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
	report("requeued-on-second", rc == 2, rc);
	rc = ftx(&word, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
	report("left-on-first", rc == 1, rc);
	for (int i = 0; i < WAITERS; i++) {
		pthread_join(t[i], NULL);
	}
}

static void on_signal(int signo)
{
	(void)signo;
}

static void *interrupted(void *arg)
{
	asleep++;
	*(long *)arg = ftx(&word, FUTEX_WAIT_PRIVATE, 0, NULL, NULL, 0);
	return NULL;
}

/* A signal with a handler (and no SA_RESTART) ends the wait with EINTR; it
 * reaches the thread by the id clone stored, so this checks that too. */
static void check_signal(void)
{
	struct sigaction sa = {.sa_handler = on_signal};
	pthread_t t;
	long rc = 0;
	asleep = 0;
	sigaction(SIGUSR1, &sa, NULL);
	pthread_create(&t, NULL, interrupted, &rc);
	settle(&asleep, 1);
	int killed = pthread_kill(t, SIGUSR1);
	pthread_join(t, NULL);
	report("signal-interrupts-wait", killed == 0 && rc == -EINTR, rc);
}

static _Thread_local int mine;

static void *tls_and_tid(void *arg)
{
	int *slot = arg;
	mine = *slot;
	usleep(1000);
	*slot = mine == *slot ? (int)syscall(SYS_gettid) : -1;
	return &mine;
}

/* Threads made and joined many times: own thread-local storage each, an id
 * that is not the main thread's, and no join that never ends. */
static void check_churn(void)
{
	long bad = 0, main_tid = syscall(SYS_gettid);
	for (int i = 0; i < CHURN; i++) {
		pthread_t a, b;
		int x = i + 1, y = -i - 1;
		void *ta, *tb;
		pthread_create(&a, NULL, tls_and_tid, &x);
		pthread_create(&b, NULL, tls_and_tid, &y);
		pthread_join(a, &ta);
		pthread_join(b, &tb);
		bad += x <= 0 || y <= 0 || x == y || x == main_tid || ta == (void *)&mine;
	}
	report("churn-tls-tid-join", bad == 0, bad);
	report("set-tid-address", syscall(SYS_set_tid_address, &other) == main_tid, main_tid);
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int generation;

static void *cond_waiter(void *arg)
{
	(void)arg;
	for (int g = 0; g < CHURN; g++) {
		pthread_mutex_lock(&lock);
		asleep++;
		while (generation <= g) {
			pthread_cond_wait(&cond, &lock);
		}
		pthread_mutex_unlock(&lock);
	}
	return NULL;
}

/* Broadcasts to four waiters, round after round: a waiter lost in the
 * requeue from the condition variable to the mutex hangs here. */
static void check_broadcast(void)
{
	pthread_t t[WAITERS];
	asleep = 0;
	for (int i = 0; i < WAITERS; i++) {
		pthread_create(&t[i], NULL, cond_waiter, NULL);
	}
	for (int g = 0; g < CHURN; g++) {
		while (asleep < (g + 1) * WAITERS) {
			sched_yield();
		}
		pthread_mutex_lock(&lock);
		generation++;
		pthread_cond_broadcast(&cond);
		pthread_mutex_unlock(&lock);
	}
	for (int i = 0; i < WAITERS; i++) {
		pthread_join(t[i], NULL);
	}
	struct timespec at = in_ms(CLOCK_REALTIME, 50);
	pthread_mutex_lock(&lock);
	int rc = pthread_cond_timedwait(&cond, &lock, &at);
	pthread_mutex_unlock(&lock);
	report("cond-broadcast-rounds", generation == CHURN, generation);
	report("cond-timedwait", rc == ETIMEDOUT, rc);
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	check_timeouts();
	check_refusals();
	check_bitset_wake();
	check_requeue();
	check_signal();
	check_churn();
	check_broadcast();
	printf("futex: %s\n", failures == 0 ? "all ok" : "FAILED");
	return failures == 0 ? 0 : 1;
}
