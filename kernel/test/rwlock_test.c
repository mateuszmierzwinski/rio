/* The reader/writer lock with real threads.
 *
 * The kernel's model: every caller holds the one kernel lock, and a waiter
 * lets it go through the sleep port. Here that lock is `bkl`, a mutex each
 * thread holds while it is "in the kernel", and the sleep port waits on a
 * condition variable over it — so a thread blocked in `rwlock_take_*`
 * releases `bkl` exactly as `sched_wait_on` releases the kernel lock. A
 * holder "waits for its device" by dropping `bkl` (`device_wait`).
 *
 * Each case asks what a wrong lock would do: a lock that excluded readers
 * from each other fails the first, one without the writer's closed door
 * lets the late reader in before the writer in the third. */
#include "core/rwlock.h"

#include <pthread.h>
#include <stdbool.h>
#include <time.h>

#include "ktest.h"

#define SETTLE_MS 100 /* long enough for a thread that could get in to do so */

static pthread_mutex_t bkl = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t woken = PTHREAD_COND_INITIALIZER;
static struct rwlock lock;

/* One bounded wait with `bkl` released, as the kernel's sleeper. */
static void cond_wait(void *self, const void *chan) {
    struct timespec until;
    (void)self;
    (void)chan;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 5000000L;
    until.tv_sec += until.tv_nsec / 1000000000L;
    until.tv_nsec %= 1000000000L;
    (void)pthread_cond_timedwait(&woken, &bkl, &until);
}

static void cond_wake(void *self, const void *chan) {
    (void)self;
    (void)chan;
    pthread_cond_broadcast(&woken);
}

static void sleep_ms(int ms) {
    struct timespec t = {.tv_sec = 0, .tv_nsec = (long)ms * 1000000L};
    nanosleep(&t, NULL);
}

/* A holder waiting for its device: the kernel lock goes for `ms`. */
static void device_wait(int ms) {
    pthread_mutex_unlock(&bkl);
    sleep_ms(ms);
    pthread_mutex_lock(&bkl);
}

/* What each thread has done, read under `bkl`. */
static volatile int inside_shared;
static volatile int max_shared;
static volatile int order[4];
static volatile int order_n;

static void note(int who) {
    order[order_n++] = who;
}

static void reset(void) {
    rwlock_init(&lock, (struct sleep_port){.wait = cond_wait, .wake_all = cond_wake});
    inside_shared = max_shared = order_n = 0;
}

/* A reader that holds the lock across a 2 * SETTLE_MS device wait. */
static void *slow_reader(void *arg) {
    pthread_mutex_lock(&bkl);
    rwlock_take_shared(&lock);
    note((int)(long)arg);
    inside_shared++;
    max_shared = inside_shared > max_shared ? inside_shared : max_shared;
    device_wait(2 * SETTLE_MS);
    inside_shared--;
    rwlock_give_shared(&lock);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

static void *writer(void *arg) {
    pthread_mutex_lock(&bkl);
    rwlock_take_exclusive(&lock);
    note((int)(long)arg);
    rwlock_give_exclusive(&lock);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

static void *quick_reader(void *arg) {
    pthread_mutex_lock(&bkl);
    rwlock_take_shared(&lock);
    note((int)(long)arg);
    rwlock_give_shared(&lock);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

static void start(pthread_t *t, void *(*fn)(void *), long who) {
    pthread_create(t, NULL, fn, (void *)who);
    sleep_ms(SETTLE_MS / 4);
}

/* Two readers, each holding across a device wait, are inside together. */
static void test_two_readers_are_inside_at_once(void) {
    pthread_t a, b;
    reset();
    start(&a, slow_reader, 1);
    start(&b, slow_reader, 2);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    KTEST_CHECK(max_shared == 2);
}

/* A reader that arrives while a writer holds the lock waits for it. */
static void test_a_writer_excludes_readers(void) {
    pthread_t r;
    reset();
    pthread_mutex_lock(&bkl);
    rwlock_take_exclusive(&lock);
    pthread_mutex_unlock(&bkl);
    start(&r, quick_reader, 1);
    sleep_ms(SETTLE_MS);
    pthread_mutex_lock(&bkl);
    KTEST_CHECK(order_n == 0); /* still outside */
    rwlock_give_exclusive(&lock);
    pthread_mutex_unlock(&bkl);
    pthread_join(r, NULL);
    KTEST_CHECK(order_n == 1 && lock.shared_waits == 1u);
}

/* A writer excludes another writer, and readers exclude a writer. */
static void test_a_writer_waits_for_the_reader_inside(void) {
    pthread_t r, w;
    reset();
    start(&r, slow_reader, 1);
    start(&w, writer, 2);
    pthread_mutex_lock(&bkl);
    KTEST_CHECK(order_n == 1 && lock.writers_waiting == 1u);
    pthread_mutex_unlock(&bkl);
    pthread_join(r, NULL);
    pthread_join(w, NULL);
    KTEST_CHECK(order_n == 2 && order[0] == 1 && order[1] == 2);
}

/* The closed door: reader 1 inside, a writer waiting, then reader 3 —
 * which must go after the writer, though the lock is only held shared. */
static void test_a_waiting_writer_blocks_a_new_reader(void) {
    pthread_t r1, w, r3;
    reset();
    start(&r1, slow_reader, 1);
    start(&w, writer, 2);
    start(&r3, quick_reader, 3);
    pthread_join(r1, NULL);
    pthread_join(w, NULL);
    pthread_join(r3, NULL);
    KTEST_CHECK(order_n == 3 && order[0] == 1 && order[1] == 2 && order[2] == 3);
    KTEST_CHECK(lock.readers == 0u && !lock.writer && lock.writers_waiting == 0u);
}

/* What the port is told about holding: +1 for a reader inside, a writer
 * inside, **and a writer still waiting** (its place in the queue already
 * holds readers back), -1 when each lets go. The kernel counts it per thread
 * so an exit never ends a thread with its release unrun (2026-12-16). */
static volatile int held_now;
static volatile int held_peak;

static void count_held(void *self, int32_t delta) {
    (void)self;
    held_now += delta;
    held_peak = held_now > held_peak ? held_now : held_peak;
}

static void *waiting_writer(void *arg) {
    (void)arg;
    pthread_mutex_lock(&bkl);
    rwlock_take_exclusive(&lock);
    rwlock_give_exclusive(&lock);
    pthread_mutex_unlock(&bkl);
    return NULL;
}

static void test_the_port_is_told_what_is_held(void) {
    pthread_t w;
    reset();
    lock.sleep.held = count_held;
    held_now = held_peak = 0;
    pthread_mutex_lock(&bkl);
    rwlock_take_shared(&lock);
    KTEST_CHECK(held_now == 1);
    pthread_mutex_unlock(&bkl);
    start(&w, waiting_writer, 0);
    sleep_ms(50);
    pthread_mutex_lock(&bkl);
    KTEST_CHECK(held_now == 2 && lock.writers_waiting == 1u);  /* the queued writer holds too */
    rwlock_give_shared(&lock);
    pthread_mutex_unlock(&bkl);
    pthread_join(w, NULL);
    KTEST_CHECK(held_now == 0 && held_peak == 2);
}

/* **The port's three steps** (plan K4.2, stage 2b), with one thread and a port that plays the holder:
 * an uncontended take expects nothing; a contended one expects before the look that decides, and
 * either takes back its expectation (the holder left before that look) or waits. */
static struct rwlock stepped;
static int expects, unexpects, step_waits;
static bool leaves_at_the_expect;

static void step_expect(void *self, const void *chan) {
    (void)self;
    expects++;
    KTEST_CHECK(chan == &stepped);
    if (leaves_at_the_expect) {
        rwlock_give_exclusive(&stepped);
    }
}

static void step_unexpect(void *self) {
    (void)self;
    unexpects++;
}

static void step_wait(void *self, const void *chan) {
    (void)self, (void)chan;
    step_waits++;
    KTEST_CHECK(expects == unexpects + step_waits); /* never a wait without its expectation */
    rwlock_give_exclusive(&stepped);
}

static void stepped_take(bool holder_leaves_at_the_expect, bool exclusive) {
    rwlock_init(&stepped, (struct sleep_port){.wait = step_wait, .expect = step_expect, .unexpect = step_unexpect});
    expects = unexpects = step_waits = 0;
    leaves_at_the_expect = holder_leaves_at_the_expect;
    rwlock_take_exclusive(&stepped);
    KTEST_CHECK(expects == 0 && step_waits == 0); /* nobody in the way: no step taken */
    if (exclusive) {
        rwlock_take_exclusive(&stepped);
        rwlock_give_exclusive(&stepped);
    } else {
        rwlock_take_shared(&stepped);
        rwlock_give_shared(&stepped);
    }
    KTEST_CHECK(expects == 1);
    KTEST_CHECK(unexpects == (holder_leaves_at_the_expect ? 1 : 0));
    KTEST_CHECK(step_waits == (holder_leaves_at_the_expect ? 0 : 1));
}

static void test_a_take_in_three_steps(void) {
    stepped_take(true, false);
    stepped_take(false, false);
    stepped_take(true, true);
    stepped_take(false, true);
}

int main(void) {
    KTEST_RUN(test_a_take_in_three_steps);
    KTEST_RUN(test_two_readers_are_inside_at_once);
    KTEST_RUN(test_a_writer_excludes_readers);
    KTEST_RUN(test_a_writer_waits_for_the_reader_inside);
    KTEST_RUN(test_a_waiting_writer_blocks_a_new_reader);
    KTEST_RUN(test_the_port_is_told_what_is_held);
    return ktest_failures();
}
