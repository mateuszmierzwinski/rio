/* Condition waits with a deadline (core/waitq.h, plan C0.4).
 *
 * The fake sleep port stands in for the scheduler: each sleep advances the
 * fake clock by 1 ms and lets "the other thread" act when its moment comes,
 * which is how an event lands between a check and a sleep. */
#include "core/waitq.h"
#include "core/errno.h"
#include "ktest.h"

#define MS 1000000ull

static uint64_t now;
static uint64_t event_at = UINT64_MAX;
static bool happened;
static int slept;

static uint64_t fake_now(void *self) {
    (void)self;
    return now;
}

static void fake_wait(void *self, const void *chan) {
    (void)self;
    (void)chan;
    slept++;
    now += MS;
    if (now >= event_at) {
        happened = true;
    }
}

static void fake_wake_all(void *self, const void *chan) {
    (void)self;
    (void)chan;
}

static bool has_happened(void *ctx) {
    (void)ctx;
    return happened;
}

static struct waitq wq;

static void reset(uint64_t at) {
    now = 0;
    event_at = at;
    happened = false;
    slept = 0;
    struct sleep_port s = {.wait = fake_wait, .wake_all = fake_wake_all};
    struct clock_port c = {fake_now, NULL};
    waitq_init(&wq, s, c);
}

static void a_true_condition_never_sleeps(void) {
    reset(0);
    happened = true;
    KTEST_CHECK(waitq_wait(&wq, has_happened, NULL, 10 * MS) == KERR_OK);
    KTEST_CHECK(slept == 0 && wq.sleeps == 0);
}

static void an_event_mid_wait_ends_it(void) {
    reset(3 * MS);
    KTEST_CHECK(waitq_wait(&wq, has_happened, NULL, 10 * MS) == KERR_OK);
    KTEST_CHECK(slept == 3 && wq.timeouts == 0);
}

static void no_event_times_out_at_the_deadline(void) {
    reset(UINT64_MAX);
    KTEST_CHECK(waitq_wait(&wq, has_happened, NULL, 5 * MS) == KERR_TIMEDOUT);
    KTEST_CHECK(now == 5 * MS && wq.timeouts == 1);
}

/* An event landing exactly at the deadline is an event, not a timeout. */
static void an_event_at_the_deadline_is_not_a_timeout(void) {
    reset(5 * MS);
    KTEST_CHECK(waitq_wait(&wq, has_happened, NULL, 5 * MS) == KERR_OK);
}

static void a_past_deadline_checks_once_and_does_not_sleep(void) {
    reset(UINT64_MAX);
    now = 9 * MS;
    KTEST_CHECK(waitq_wait(&wq, has_happened, NULL, 5 * MS) == KERR_TIMEDOUT);
    KTEST_CHECK(slept == 0);
}

int main(void) {
    KTEST_RUN(a_true_condition_never_sleeps);
    KTEST_RUN(an_event_mid_wait_ends_it);
    KTEST_RUN(no_event_times_out_at_the_deadline);
    KTEST_RUN(an_event_at_the_deadline_is_not_a_timeout);
    KTEST_RUN(a_past_deadline_checks_once_and_does_not_sleep);
    return ktest_failures();
}
