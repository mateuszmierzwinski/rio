/* One-shot timers (core/ktimer.h, plan C0.4). */
#include "core/ktimer.h"
#include "ktest.h"
#include <string.h>

static struct ktimer_queue q;
static char order[64];

static void note(struct ktimer *t, void *ctx) {
    (void)t;
    strcat(order, (const char *)ctx);
}

static struct ktimer self_timer;
static int self_fired;

/* rearm_in_the_past arms itself again for a deadline already gone. */
static void rearm_in_the_past(struct ktimer *t, void *ctx) {
    (void)ctx;
    self_fired++;
    ktimer_arm(&q, t, 0, rearm_in_the_past, NULL);
}

static struct ktimer other;

/* arm_other moves another (due, not yet fired) timer later: it must then
 * not fire in this expiry, and the queue must stay whole. */
static void arm_other(struct ktimer *t, void *ctx) {
    (void)t;
    strcat(order, (const char *)ctx);
    ktimer_arm(&q, &other, 1000, note, "o");
}

static void fires_in_deadline_order_fifo_among_equals(void) {
    struct ktimer a = {0}, b = {0}, c = {0}, d = {0};
    ktimer_queue_init(&q);
    order[0] = '\0';
    ktimer_arm(&q, &a, 30, note, "a");
    ktimer_arm(&q, &b, 10, note, "b");
    ktimer_arm(&q, &c, 10, note, "c");
    ktimer_arm(&q, &d, 50, note, "d");
    KTEST_CHECK(ktimer_next(&q) == 10);
    KTEST_CHECK(ktimer_expire(&q, 5) == 0 && order[0] == '\0');
    KTEST_CHECK(ktimer_expire(&q, 30) == 3);
    KTEST_CHECK_STR(order, "bca");
    KTEST_CHECK(ktimer_next(&q) == 50 && !a.armed && d.armed);
}

static void cancel_and_rearm(void) {
    struct ktimer a = {0}, b = {0};
    ktimer_queue_init(&q);
    order[0] = '\0';
    ktimer_arm(&q, &a, 10, note, "a");
    ktimer_arm(&q, &b, 20, note, "b");
    KTEST_CHECK(ktimer_cancel(&q, &a) && !ktimer_cancel(&q, &a));
    ktimer_arm(&q, &b, 5, note, "B"); /* moved earlier, not duplicated */
    KTEST_CHECK(ktimer_expire(&q, 100) == 1);
    KTEST_CHECK_STR(order, "B");
    KTEST_CHECK(ktimer_next(&q) == KTIMER_NEVER);
}

static void a_rearm_in_the_past_cannot_loop_one_expiry(void) {
    ktimer_queue_init(&q);
    self_fired = 0;
    ktimer_arm(&q, &self_timer, 0, rearm_in_the_past, NULL);
    KTEST_CHECK(ktimer_expire(&q, 10) == 1 && self_fired == 1);
    KTEST_CHECK(ktimer_expire(&q, 10) == 1 && self_fired == 2);
    ktimer_cancel(&q, &self_timer);
}

static void a_callback_may_move_another_due_timer(void) {
    struct ktimer a = {0};
    ktimer_queue_init(&q);
    order[0] = '\0';
    other = (struct ktimer){0};
    ktimer_arm(&q, &a, 10, arm_other, "a");
    ktimer_arm(&q, &other, 20, note, "x");
    KTEST_CHECK(ktimer_expire(&q, 50) == 1);
    KTEST_CHECK_STR(order, "a");
    KTEST_CHECK(ktimer_next(&q) == 1000 && other.armed);
    KTEST_CHECK(ktimer_expire(&q, 1000) == 1);
    KTEST_CHECK_STR(order, "ao");
}

int main(void) {
    KTEST_RUN(fires_in_deadline_order_fifo_among_equals);
    KTEST_RUN(cancel_and_rearm);
    KTEST_RUN(a_rearm_in_the_past_cannot_loop_one_expiry);
    KTEST_RUN(a_callback_may_move_another_due_timer);
    return ktest_failures();
}
