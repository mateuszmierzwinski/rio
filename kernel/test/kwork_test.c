/* Deferred and delayed work (core/kwork.h, plan C0.4). */
#include "core/kwork.h"
#include "ktest.h"
#include <string.h>

static struct kwork_queue wq;
static int runs_a, runs_b, wakes;
static struct kwork a, b, self_q;

static void run_a(struct kwork *w) {
    (void)w;
    runs_a++;
}

static void run_b(struct kwork *w) {
    (void)w;
    runs_b++;
}

static void requeue_self(struct kwork *w) {
    runs_a++;
    kwork_queue(&wq, w);
}

static void fake_wake(void *self, const void *chan) {
    (void)self;
    KTEST_CHECK(chan == &wq);
    wakes++;
}

static const struct sleep_port wake_port = {.wake_all = fake_wake};

static void queued_once_run_once_and_the_worker_is_woken(void) {
    kwork_queue_init(&wq, &wake_port);
    kwork_init(&a, run_a);
    runs_a = wakes = 0;
    KTEST_CHECK(kwork_queue(&wq, &a));
    KTEST_CHECK(!kwork_queue(&wq, &a)); /* already queued */
    KTEST_CHECK(wakes == 1);
    KTEST_CHECK(kwork_run_pending(&wq) == 1 && runs_a == 1);
    KTEST_CHECK(kwork_run_pending(&wq) == 0 && wq.ran == 1);
}

static void cancel_from_the_middle_keeps_the_queue_whole(void) {
    struct kwork c;
    kwork_queue_init(&wq, NULL);
    kwork_init(&a, run_a);
    kwork_init(&b, run_b);
    kwork_init(&c, run_a);
    runs_a = runs_b = 0;
    kwork_queue(&wq, &a);
    kwork_queue(&wq, &b);
    kwork_queue(&wq, &c);
    KTEST_CHECK(kwork_cancel(&wq, &b) && !kwork_cancel(&wq, &b));
    KTEST_CHECK(kwork_cancel(&wq, &c)); /* the tail */
    kwork_queue(&wq, &b);               /* the tail pointer still works */
    KTEST_CHECK(kwork_run_pending(&wq) == 2 && runs_a == 1 && runs_b == 1);
}

static void work_that_requeues_itself_runs_once_per_pass(void) {
    kwork_queue_init(&wq, NULL);
    kwork_init(&self_q, requeue_self);
    runs_a = 0;
    kwork_queue(&wq, &self_q);
    KTEST_CHECK(kwork_run_pending(&wq) == 1 && runs_a == 1);
    KTEST_CHECK(kwork_run_pending(&wq) == 1 && runs_a == 2);
    kwork_cancel(&wq, &self_q);
}

static void delayed_work_queues_at_its_deadline(void) {
    struct ktimer_queue timers;
    struct kdelayed_work d;
    ktimer_queue_init(&timers);
    kwork_queue_init(&wq, NULL);
    kdelayed_init(&d, &wq, run_b);
    runs_b = 0;
    kdelayed_schedule(&d, &timers, 100);
    kdelayed_schedule(&d, &timers, 200); /* moved, not doubled */
    ktimer_expire(&timers, 150);
    KTEST_CHECK(kwork_run_pending(&wq) == 0);
    ktimer_expire(&timers, 200);
    KTEST_CHECK(kwork_run_pending(&wq) == 1 && runs_b == 1);
}

static void delayed_work_cancels_at_either_stage(void) {
    struct ktimer_queue timers;
    struct kdelayed_work d;
    ktimer_queue_init(&timers);
    kwork_queue_init(&wq, NULL);
    kdelayed_init(&d, &wq, run_b);
    runs_b = 0;
    kdelayed_schedule(&d, &timers, 100);
    KTEST_CHECK(kdelayed_cancel(&d, &timers)); /* before the deadline */
    ktimer_expire(&timers, 500);
    kdelayed_schedule(&d, &timers, 600);
    ktimer_expire(&timers, 600);
    KTEST_CHECK(kdelayed_cancel(&d, &timers)); /* queued, not yet run */
    KTEST_CHECK(!kdelayed_cancel(&d, &timers));
    KTEST_CHECK(kwork_run_pending(&wq) == 0 && runs_b == 0);
}

int main(void) {
    KTEST_RUN(queued_once_run_once_and_the_worker_is_woken);
    KTEST_RUN(cancel_from_the_middle_keeps_the_queue_whole);
    KTEST_RUN(work_that_requeues_itself_runs_once_per_pass);
    KTEST_RUN(delayed_work_queues_at_its_deadline);
    KTEST_RUN(delayed_work_cancels_at_either_stage);
    return ktest_failures();
}
