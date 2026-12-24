/* The soonest deadline, from the heap.
 *
 * A wrong answer here is a sleeper woken late or never: the scheduler arms
 * its timer for what these say is soonest and wakes what they say is due.
 * So it is held, step by step, against the dumbest possible model (an
 * array asked in full), through a long random run of sleeping, waking
 * early, sleeping again and time passing, by milliseconds and by minutes.
 */
#include "core/deadlines.h"

#include <stdlib.h>

#include "ktest.h"

/* The model: each slot's deadline, 0 when it does not sleep. */
static uint64_t sleeps_until[DEADLINES_SLOTS];

static bool still(void *ctx, uint32_t slot, uint64_t at) {
    (void)ctx;
    return sleeps_until[slot] == at;
}

static uint64_t model_soonest(void) {
    uint64_t soonest = 0;
    for (uint32_t i = 0; i < DEADLINES_SLOTS; i++) {
        if (sleeps_until[i] != 0 && (soonest == 0 || sleeps_until[i] < soonest)) {
            soonest = sleeps_until[i];
        }
    }
    return soonest;
}

static uint32_t model_due(uint64_t now) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < DEADLINES_SLOTS; i++) {
        n += sleeps_until[i] != 0 && sleeps_until[i] <= now ? 1u : 0u;
    }
    return n;
}

static struct deadline_heap heap;

static void set(uint32_t slot, uint64_t at) {
    sleeps_until[slot] = at;
    deadline_heap_set(&heap, slot, at);
}

static uint64_t soonest(void) {
    return deadline_heap_soonest(&heap, still, NULL);
}

static uint32_t take_due(uint64_t now) {
    return deadline_heap_take_due(&heap, now, still, NULL);
}

static void fresh(void) {
    heap = (struct deadline_heap){0};
    for (uint32_t i = 0; i < DEADLINES_SLOTS; i++) {
        sleeps_until[i] = 0;
    }
}

/* Takes everything due and says whether it was exactly the model's due set. */
static bool wakes_what_is_due(uint64_t now) {
    uint32_t want = model_due(now), got = 0;
    for (uint32_t s = take_due(now); s != DEADLINES_NONE; s = take_due(now)) {
        if (s >= DEADLINES_SLOTS || sleeps_until[s] == 0 || sleeps_until[s] > now) {
            return false; /* woke one that is not due */
        }
        sleeps_until[s] = 0;
        got++;
    }
    return got == want;
}

static void test_the_simple_cases(void) {
    const uint64_t ms = 1000000ull;
    fresh();
    KTEST_CHECK(soonest() == 0 && take_due(5 * ms) == DEADLINES_NONE);
    set(3, 50 * ms);
    set(4, 20 * ms);
    set(5, 20 * ms + 1); /* the same millisecond, a nanosecond later */
    KTEST_CHECK(soonest() == 20 * ms);
    set(4, 90 * ms); /* slept again, until later: its old time is nobody's */
    KTEST_CHECK(soonest() == 20 * ms + 1);
    sleeps_until[5] = 0; /* woken early, and nobody told the structure */
    KTEST_CHECK(soonest() == 50 * ms);
    KTEST_CHECK(take_due(49 * ms) == DEADLINES_NONE);
    KTEST_CHECK(take_due(50 * ms) == 3);
    sleeps_until[3] = 0;
    KTEST_CHECK(soonest() == 90 * ms && take_due(89 * ms) == DEADLINES_NONE);
    set(7, 3600000 * ms); /* an hour off */
    set(8, 10 * ms);      /* and one that was due before it was set */
    KTEST_CHECK(soonest() == 10 * ms && wakes_what_is_due(100 * ms));
    KTEST_CHECK(soonest() == 3600000 * ms);
    KTEST_CHECK(!wakes_what_is_due(3599999 * ms) || model_due(3599999 * ms) == 0);
    KTEST_CHECK(take_due(3600000 * ms) == 7);
}

/* A long random life, each answer held against the model. */
static void a_random_life(unsigned seed) {
    uint64_t now = 1000000007ull;
    bool agreed = true;
    fresh();
    srand(seed);
    for (uint32_t step = 0; step < 200000 && agreed; step++) {
        uint32_t slot = (uint32_t)rand() % DEADLINES_SLOTS;
        switch (rand() % 8) {
        case 0: /* woken early, silently */
            sleeps_until[slot] = 0;
            break;
        case 1: /* time passes: a little, or (rarely) a great deal */
            now += rand() % 50 == 0 ? (uint64_t)(rand() % 900) * 1000000000ull : (uint64_t)(rand() % 5000000);
            agreed = wakes_what_is_due(now);
            break;
        case 2: /* a long sleep */
            set(slot, now + (uint64_t)(rand() % 100000) * 1000000ull + 1u);
            break;
        default: /* a short one: what a program's timers are */
            set(slot, now + (uint64_t)(rand() % 20000000) + 1u);
            break;
        }
        agreed = agreed && soonest() == model_soonest();
    }
    KTEST_CHECK(agreed);
    now += 200000000000ull;
    KTEST_CHECK(wakes_what_is_due(now) && soonest() == 0 && model_soonest() == 0);
}

static void test_random_lives(void) {
    for (unsigned seed = 1; seed <= 5; seed++) {
        a_random_life(seed);
    }
}

static void test_what_is_not_a_slot_or_a_time(void) {
    fresh();
    deadline_heap_set(&heap, DEADLINES_SLOTS, 5);
    deadline_heap_set(&heap, 1, 0);
    KTEST_CHECK(deadline_heap_soonest(&heap, still, NULL) == 0);
}

int main(void) {
    KTEST_RUN(test_the_simple_cases);
    KTEST_RUN(test_random_lives);
    KTEST_RUN(test_what_is_not_a_slot_or_a_time);
    return ktest_failures();
}
