/* waitq — see waitq.h (plan C0.4). */
#include "core/waitq.h"

#include "core/errno.h"

void waitq_init(struct waitq *wq, struct sleep_port sleep, struct clock_port clock) {
    *wq = (struct waitq){.sleep = sleep, .clock = clock};
}

int waitq_wait(struct waitq *wq, bool (*cond)(void *ctx), void *ctx, uint64_t deadline_ns) {
    for (;;) {
        if (cond(ctx)) {
            return KERR_OK;
        }
        if (wq->clock.now_ns(wq->clock.self) >= deadline_ns) {
            wq->timeouts++;
            return KERR_TIMEDOUT;
        }
        if (wq->sleep.expect != NULL) {
            wq->sleep.expect(wq->sleep.self, wq);
            if (cond(ctx)) { /* the look that counts: after the expectation */
                wq->sleep.unexpect(wq->sleep.self);
                return KERR_OK;
            }
        }
        wq->sleeps++;
        wq->sleep.wait(wq->sleep.self, wq);
    }
}

void waitq_wake(struct waitq *wq) {
    wq->sleep.wake_all(wq->sleep.self, wq);
}
