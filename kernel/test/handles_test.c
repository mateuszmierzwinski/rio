/* Generation-checked handles (core/handles.h, plan C0.5).
 *
 * Written as an attacker would probe a driver's per-file table: stale
 * handles, a freed slot's next tenant, forged bits above the generation,
 * handle 0, a full table, and a generation that wraps. */
#include "core/handles.h"
#include "ktest.h"
#include <stdint.h>

#define BITS 3u /* 8 slots: small enough to fill and to wrap */
static void *objs[1u << BITS];
static uint32_t gens[1u << BITS];
static struct handles h;
static int a, b, c;

static void setup(void) {
    KTEST_CHECK(handles_init(&h, objs, gens, BITS));
}

static void init_refuses_bad_storage(void) {
    struct handles x = {0};
    KTEST_CHECK(!handles_init(&x, NULL, gens, BITS));
    KTEST_CHECK(!handles_init(&x, objs, NULL, BITS));
    KTEST_CHECK(!handles_init(&x, objs, gens, 0));
    KTEST_CHECK(!handles_init(&x, objs, gens, HANDLES_MAX_SLOT_BITS + 1u));
    KTEST_CHECK(!handles_init(NULL, objs, gens, BITS));
}

static void add_find_remove(void) {
    setup();
    uint32_t ha = handles_add(&h, &a);
    KTEST_CHECK(ha != 0 && handles_find(&h, ha) == &a);
    KTEST_CHECK(handles_add(&h, NULL) == 0);
    KTEST_CHECK(handles_remove(&h, ha) == &a);
    KTEST_CHECK(handles_find(&h, ha) == NULL);
    KTEST_CHECK(handles_remove(&h, ha) == NULL); /* twice: nothing */
    KTEST_CHECK(h.used == 0);
}

/* The freed slot's next tenant is out of reach of the old handle. */
static void a_stale_handle_never_reaches_the_next_tenant(void) {
    setup();
    uint32_t old = handles_add(&h, &a);
    handles_remove(&h, old);
    uint32_t mine = 0;
    for (uint32_t i = 0; i < (1u << BITS); i++) { /* walk until a's slot is reused */
        uint32_t x = handles_add(&h, &b);
        if ((x & ((1u << BITS) - 1u)) == (old & ((1u << BITS) - 1u))) {
            mine = x;
            break;
        }
    }
    KTEST_CHECK(mine != 0 && mine != old);
    KTEST_CHECK(handles_find(&h, old) == NULL);
    KTEST_CHECK(handles_remove(&h, old) == NULL);
    KTEST_CHECK(handles_find(&h, mine) == &b);
}

static void forged_and_zero_handles_find_nothing(void) {
    setup();
    uint32_t ha = handles_add(&h, &a);
    KTEST_CHECK(handles_find(&h, 0) == NULL);
    KTEST_CHECK(handles_find(&h, ha ^ (1u << 31)) == NULL);     /* generation forged */
    KTEST_CHECK(handles_find(&h, ha + (1u << BITS)) == NULL);   /* next generation */
    KTEST_CHECK(handles_find(&h, (ha & ~((1u << BITS) - 1u)) | ((ha + 1u) & 7u)) == NULL);
    KTEST_CHECK(handles_find(&h, ha) == &a);
}

static void a_full_table_refuses_and_counts(void) {
    static int many[1u << BITS];
    setup();
    for (uint32_t i = 0; i < (1u << BITS); i++) {
        KTEST_CHECK(handles_add(&h, &many[i]) != 0);
    }
    KTEST_CHECK(handles_add(&h, &c) == 0);
    KTEST_CHECK(h.refused == 1 && h.used == (1u << BITS));
}

/* Ten thousand cycles through the slots: generations wrap past 0 (with 3
 * slot bits a generation has 29 bits; force the wrap by hand), and no
 * handle is ever 0 or equal to the one before. */
static void generations_wrap_past_zero(void) {
    setup();
    uint32_t prev = 0;
    for (int i = 0; i < 10000; i++) {
        uint32_t x = handles_add(&h, &a);
        KTEST_CHECK(x != 0 && x != prev);
        prev = x;
        handles_remove(&h, x);
    }
    gens[0] = (1u << (32u - BITS)) - 1u; /* the last generation */
    h.hint = 0;
    uint32_t last = handles_add(&h, &a);
    handles_remove(&h, last);
    KTEST_CHECK(gens[0] == 1u);
    h.hint = 0;
    uint32_t wrapped = handles_add(&h, &a);
    KTEST_CHECK(wrapped != 0 && wrapped != last && handles_find(&h, last) == NULL);
}

static bool count_stop_at_two(uint32_t handle, void *obj, void *ctx) {
    int *n = ctx;
    (void)handle;
    (void)obj;
    return ++*n < 2;
}

static void each_visits_live_entries_and_stops(void) {
    setup();
    handles_add(&h, &a);
    uint32_t hb = handles_add(&h, &b);
    handles_add(&h, &c);
    handles_remove(&h, hb);
    int n = 0;
    KTEST_CHECK(handles_each(&h, count_stop_at_two, &n) == 2);
}

static void BenchmarkAddFindRemove(void) {
    setup();
    for (int i = 0; i < 1000000; i++) {
        uint32_t x = handles_add(&h, &a);
        (void)handles_find(&h, x);
        handles_remove(&h, x);
    }
}

int main(void) {
    KTEST_RUN(init_refuses_bad_storage);
    KTEST_RUN(add_find_remove);
    KTEST_RUN(a_stale_handle_never_reaches_the_next_tenant);
    KTEST_RUN(forged_and_zero_handles_find_nothing);
    KTEST_RUN(a_full_table_refuses_and_counts);
    KTEST_RUN(generations_wrap_past_zero);
    KTEST_RUN(each_visits_live_entries_and_stops);
    KTEST_RUN(BenchmarkAddFindRemove);
    return ktest_failures();
}
