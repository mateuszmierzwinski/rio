#include "core/waitmark.h"

#include <stddef.h>
#include <stdint.h>

#include "ktest.h"

/* One sleeper and one waker, every order of their steps. The sleeper: begin, look at the condition,
 * then sleep unless the look found it true or the mark says a wake came. The waker: make the
 * condition true, then wake. Whatever the order, the sleeper must not end asleep. */
struct world {
    struct waitmark mark;
    bool condition, asleep, saw_it, done;
    int sleeper_step, waker_step;
};

static int chan_a, chan_b;
static int losses;

static void note_a_loss(void) {
    losses++;
}

static void sleeper_steps(struct world *w) {
    switch (w->sleeper_step++) {
    case 0:
        waitmark_begin(&w->mark, &chan_a);
        break;
    case 1:
        w->saw_it = w->condition;
        break;
    default:
        if (w->saw_it) {
            waitmark_cancel(&w->mark);
        } else {
            w->asleep = waitmark_must_block(&w->mark);
        }
        w->done = true;
        break;
    }
}

static void waker_steps(struct world *w) {
    if (w->waker_step++ == 0) {
        w->condition = true;
    } else if (waitmark_wake(&w->mark, &chan_a, w->asleep)) {
        w->asleep = false;
    }
}

/* `order` has a bit a step, sleeper's when set: every way of merging three steps with two. */
static void run_in_order(uint32_t order, bool look_before_begin) {
    struct world w = {0};
    for (int i = 0; i < 5; i++) {
        bool sleepers = ((order >> i) & 1u) != 0;
        if (sleepers && w.sleeper_step < 3) {
            if (look_before_begin && w.sleeper_step < 2) {
                w.sleeper_step == 0 ? (void)(w.saw_it = w.condition) : waitmark_begin(&w.mark, &chan_a);
                w.sleeper_step++;
            } else {
                sleeper_steps(&w);
            }
        } else if (!sleepers && w.waker_step < 2) {
            waker_steps(&w);
        }
    }
    while (w.sleeper_step < 3) {
        sleeper_steps(&w);
    }
    while (w.waker_step < 2) {
        waker_steps(&w);
    }
    if (!look_before_begin) {
        KTEST_CHECK(!w.asleep);
    } else if (w.asleep) {
        note_a_loss();
    }
}


static void test_no_order_loses_a_wake(void) {
    for (uint32_t order = 0; order < 32u; order++) {
        run_in_order(order, false);
    }
}

/* The control: a sleeper that looks before it begins does lose wakes, so the test can fail. */
static void test_the_look_before_the_begin_loses_one(void) {
    losses = 0;
    for (uint32_t order = 0; order < 32u; order++) {
        run_in_order(order, true);
    }
    KTEST_CHECK(losses > 0);
}

static void test_a_wake_for_another_channel_is_not_taken(void) {
    struct waitmark m = {0};
    waitmark_begin(&m, &chan_a);
    KTEST_CHECK(!waitmark_wake(&m, &chan_b, false));
    KTEST_CHECK(!waitmark_wake(&m, NULL, false));
    KTEST_CHECK(waitmark_must_block(&m)); /* no wake came: it sleeps */
    KTEST_CHECK(!waitmark_wake(&m, &chan_b, true));
    KTEST_CHECK(waitmark_wake(&m, &chan_a, true));
    KTEST_CHECK(m.woken && m.chan == NULL);
    KTEST_CHECK(!waitmark_wake(&m, &chan_a, true)); /* once */
}

static void test_a_wake_before_the_sleep_is_seen_once(void) {
    struct waitmark m = {0};
    waitmark_begin(&m, &chan_a);
    KTEST_CHECK(!waitmark_wake(&m, &chan_a, false)); /* marked, nobody to make runnable */
    KTEST_CHECK(!waitmark_must_block(&m));
    KTEST_CHECK(m.woken && m.chan == NULL && !m.expecting);
    waitmark_begin(&m, &chan_a); /* the next sleep starts clean */
    KTEST_CHECK(!m.woken);
    KTEST_CHECK(waitmark_must_block(&m));
}

static void test_a_cancelled_begin_takes_no_wake(void) {
    struct waitmark m = {0};
    waitmark_begin(&m, &chan_a);
    waitmark_cancel(&m);
    KTEST_CHECK(!waitmark_wake(&m, &chan_a, false));
    KTEST_CHECK(!m.woken && !m.expecting);
}

int main(void) {
    KTEST_RUN(test_a_cancelled_begin_takes_no_wake);
    KTEST_RUN(test_a_wake_before_the_sleep_is_seen_once);
    KTEST_RUN(test_a_wake_for_another_channel_is_not_taken);
    KTEST_RUN(test_no_order_loses_a_wake);
    KTEST_RUN(test_the_look_before_the_begin_loses_one);
    return ktest_failures();
}
