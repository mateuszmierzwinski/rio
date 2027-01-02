/* The reader/writer lock; the contract is in rwlock.h. */
#include "core/rwlock.h"

void rwlock_init(struct rwlock *l, struct sleep_port sleep) {
    *l = (struct rwlock){.sleep = sleep};
}

/* One wait on the lock's channel; the caller looks again afterwards. The
 * `waits`th round past RWLOCK_STUCK_WAITS is reported, once. */
static void wait_once(struct rwlock *l, uint32_t *waits) {
    l->sleep.wait(l->sleep.self, l);
    if (++*waits == RWLOCK_STUCK_WAITS && l->sleep.stuck != NULL) {
        l->sleep.stuck(l->sleep.self, l);
    }
}

/* Before the look that decides a wait, and after a look that decided against one. */
static void expect(struct rwlock *l) {
    if (l->sleep.expect != NULL) {
        l->sleep.expect(l->sleep.self, l);
    }
}

static void unexpect(struct rwlock *l) {
    if (l->sleep.unexpect != NULL) {
        l->sleep.unexpect(l->sleep.self);
    }
}

/* Only when somebody waits (2027-01-02): every lookup takes and gives the volume's lock, and each give
 * went into the scheduler to wake nobody. A waiter counts itself before its last look at the lock. */
static void wake_everybody(struct rwlock *l) {
    if (l->sleep.wake_all != NULL && __atomic_load_n(&l->sleepers, __ATOMIC_ACQUIRE) != 0u) {
        l->sleep.wake_all(l->sleep.self, l);
    }
}

/* Tells the port this caller now holds (+1) or no longer holds (-1) state in
 * the lock: the reader count, the writer flag, or a place among the waiting
 * writers, any of which left behind stops every later take. */
static void note_held(struct rwlock *l, int32_t delta) {
    if (l->sleep.held != NULL) {
        l->sleep.held(l->sleep.self, delta);
    }
}

static bool reader_must_wait(const struct rwlock *l) {
    return l->writer || l->writers_waiting != 0u;
}

void rwlock_take_shared(struct rwlock *l) {
    uint32_t waits = 0;
    if (reader_must_wait(l)) {
        l->shared_waits++;
    }
    if (reader_must_wait(l)) {
        (void)__atomic_add_fetch(&l->sleepers, 1u, __ATOMIC_ACQ_REL); /* before the look that decides a wait */
        while (reader_must_wait(l)) {
            expect(l);
            if (!reader_must_wait(l)) {
                unexpect(l);
                break;
            }
            wait_once(l, &waits);
        }
        (void)__atomic_sub_fetch(&l->sleepers, 1u, __ATOMIC_ACQ_REL);
    }
    l->readers++;
    note_held(l, 1);
}

/* The last reader out lets a waiting writer in. */
void rwlock_give_shared(struct rwlock *l) {
    l->readers--;
    note_held(l, -1);
    if (l->readers == 0u) {
        wake_everybody(l);
    }
}

void rwlock_take_exclusive(struct rwlock *l) {
    bool waited = l->writer || l->readers != 0u;
    uint32_t waits = 0;
    note_held(l, 1); /* a waiting writer holds readers back already */
    l->writers_waiting++;
    if (waited) {
        (void)__atomic_add_fetch(&l->sleepers, 1u, __ATOMIC_ACQ_REL);
        while (l->writer || l->readers != 0u) {
            expect(l);
            if (!l->writer && l->readers == 0u) {
                unexpect(l);
                break;
            }
            wait_once(l, &waits);
        }
        (void)__atomic_sub_fetch(&l->sleepers, 1u, __ATOMIC_ACQ_REL);
    }
    l->writers_waiting--;
    l->writer = true;
    l->owner = l->sleep.who != NULL ? l->sleep.who(l->sleep.self) : 0u;
    l->exclusive_waits += waited ? 1u : 0u;
}

/* Every waiter is woken: the readers held back by this writer, and the next
 * writer, which then waits again only if a reader got in first — and none
 * can while a writer is still waiting. */
void rwlock_give_exclusive(struct rwlock *l) {
    l->writer = false;
    note_held(l, -1);
    wake_everybody(l);
}

bool rwlock_mine(const struct rwlock *l) {
    return l->writer && l->sleep.who != NULL && l->owner == l->sleep.who(l->sleep.self);
}
