/* Fences and sync objects (core/syncobj.h), with every allocation counted. */
#include "core/syncobj.h"

#include <stdlib.h>

#include "core/errno.h"
#include "ktest.h"

static int live, changes, allocations_left = -1;

static void *take(uint32_t bytes) {
    if (allocations_left == 0) {
        return NULL;
    }
    allocations_left -= allocations_left > 0 ? 1 : 0;
    live++;
    return calloc(1, bytes);
}

static void give(void *p) {
    live--;
    free(p);
}

static void changed(void) {
    changes++;
}

static const struct sync_ports ports = {take, give, changed};

/* Adds a fresh pending fence at `point`; the caller keeps a reference. */
static struct sync_fence *submit(struct syncobj *s, uint64_t point) {
    struct sync_fence *f = sync_fence_create(false);
    if (point == 0) {
        syncobj_replace(s, f);
    } else {
        KTEST_CHECK(syncobj_add_point(s, f, point) == KERR_OK);
    }
    return f;
}

static int find(const struct syncobj *s, uint64_t point) {
    struct sync_fence *f = NULL;
    int rc = syncobj_find(s, point, &f);
    int answer = rc != KERR_OK ? rc : sync_fence_signalled(f) ? 1 : 0;
    sync_fence_put(f);
    return answer;
}

static void a_binary_object(void) {
    struct syncobj *s = syncobj_create();
    struct sync_fence *f;
    KTEST_CHECK(find(s, 0) == KERR_INVAL);
    f = submit(s, 0);
    KTEST_CHECK(find(s, 0) == 0 && find(s, 1) == KERR_INVAL);
    changes = 0;
    sync_fence_signal(f);
    sync_fence_signal(f);
    KTEST_CHECK(find(s, 0) == 1 && changes == 1);
    syncobj_replace(s, NULL);
    KTEST_CHECK(find(s, 0) == KERR_INVAL);
    sync_fence_put(f);
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

static void a_timeline_is_reached_in_order(void) {
    struct syncobj *s = syncobj_create();
    struct sync_fence *two = submit(s, 2), *five = submit(s, 5), *nine = submit(s, 9);
    KTEST_CHECK(find(s, 10) == KERR_INVAL && syncobj_submitted(s) == 9 && syncobj_reached(s) == 0);
    sync_fence_signal(five); /* before its turn */
    KTEST_CHECK(find(s, 5) == 0 && find(s, 4) == 0 && syncobj_reached(s) == 0);
    sync_fence_signal(two);
    KTEST_CHECK(find(s, 1) == 1 && find(s, 5) == 1 && find(s, 6) == 0 && syncobj_reached(s) == 5);
    sync_fence_signal(nine);
    KTEST_CHECK(find(s, 0) == 1 && syncobj_reached(s) == 9);
    sync_fence_put(two);
    sync_fence_put(five);
    two = submit(s, 12); /* the reached points are dropped here */
    KTEST_CHECK(find(s, 3) == 1 && find(s, 9) == 1 && find(s, 12) == 0 && syncobj_reached(s) == 9);
    sync_fence_put(submit(s, 7)); /* not past the last: moved up */
    KTEST_CHECK(syncobj_submitted(s) == 12);
    sync_fence_put(two);
    sync_fence_put(nine);
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

/* What a program can do for ever must neither nest nor grow without end. */
static void a_timeline_moved_into_itself(void) {
    struct syncobj *s = syncobj_create();
    struct sync_fence *first = submit(s, 1), *all = NULL;
    int rc = KERR_OK;
    uint64_t point = 2;
    for (; rc == KERR_OK && point < 100000u; point++) {
        KTEST_CHECK(syncobj_find(s, 0, &all) == KERR_OK);
        rc = syncobj_add_point(s, all, point);
        sync_fence_put(all);
    }
    KTEST_CHECK(rc == KERR_NOMEM && point <= SYNC_POINTS_MAX + 3u);
    KTEST_CHECK(syncobj_reached(s) == 0);
    sync_fence_signal(first);
    KTEST_CHECK(syncobj_reached(s) == syncobj_submitted(s) && find(s, 0) == 1);
    KTEST_CHECK(syncobj_add_point(s, NULL, point) == KERR_OK); /* and it goes on */
    sync_fence_put(first);
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

static void many_fences_in_one_point(void) {
    struct syncobj *from = syncobj_create(), *to = syncobj_create();
    struct sync_fence *of[SYNC_LEAVES_MAX + 1u], *all = NULL;
    for (uint32_t i = 0; i < SYNC_LEAVES_MAX; i++) {
        of[i] = submit(from, i + 1u);
    }
    KTEST_CHECK(syncobj_find(from, 0, &all) == KERR_OK && syncobj_add_point(to, all, 1) == KERR_OK);
    sync_fence_put(all);
    for (uint32_t i = 0; i < SYNC_LEAVES_MAX; i++) {
        KTEST_CHECK(find(to, 1) == 0);
        sync_fence_signal(of[SYNC_LEAVES_MAX - 1u - i]);
    }
    KTEST_CHECK(find(to, 1) == 1);
    for (uint32_t i = 0; i < SYNC_LEAVES_MAX; i++) {
        sync_fence_put(of[i]);
        of[i] = submit(from, 1000u + i);
    }
    of[SYNC_LEAVES_MAX] = submit(from, 5000);
    KTEST_CHECK(syncobj_find(from, 0, &all) == KERR_OK && syncobj_add_point(to, all, 2) == KERR_NOMEM);
    KTEST_CHECK(syncobj_submitted(to) == 1);
    sync_fence_put(all);
    for (uint32_t i = 0; i <= SYNC_LEAVES_MAX; i++) {
        sync_fence_put(of[i]);
    }
    syncobj_put(from);
    syncobj_put(to);
    KTEST_CHECK(live == 0);
}

/* The longest timeline of the widest points, moved into itself: every step
 * must stay cheap, as the kernel lock is held (seconds, when each was not). */
static void the_worst_timeline(void) {
    struct syncobj *s = syncobj_create();
    struct sync_fence *of[SYNC_LEAVES_MAX], *all = NULL;
    for (uint32_t i = 0; i < SYNC_LEAVES_MAX; i++) {
        of[i] = submit(s, i + 1u);
    }
    for (uint32_t point = SYNC_LEAVES_MAX + 1u; point <= SYNC_POINTS_MAX; point++) {
        KTEST_CHECK(syncobj_find(s, 0, &all) == KERR_OK && syncobj_add_point(s, all, point) == KERR_OK);
        sync_fence_put(all);
    }
    for (uint32_t i = 1; i < SYNC_LEAVES_MAX; i++) {
        sync_fence_signal(of[i]); /* all but the oldest */
    }
    for (uint32_t look = 0; look < SYNC_POINTS_MAX; look++) {
        KTEST_CHECK(find(s, 0) == 0);
    }
    sync_fence_signal(of[0]);
    KTEST_CHECK(find(s, 0) == 1 && syncobj_reached(s) == SYNC_POINTS_MAX);
    for (uint32_t i = 0; i < SYNC_LEAVES_MAX; i++) {
        sync_fence_put(of[i]);
    }
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

static void no_memory_changes_nothing(void) {
    struct syncobj *s = syncobj_create();
    struct sync_fence *f = submit(s, 4);
    for (int left = 0; left < 1; left++) {
        allocations_left = left;
        KTEST_CHECK(syncobj_add_point(s, f, 8) == KERR_NOMEM && syncobj_submitted(s) == 4);
    }
    KTEST_CHECK(syncobj_create() == NULL && sync_fence_create(true) == NULL);
    allocations_left = -1;
    sync_fence_put(f);
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

static void waiting(void) {
    struct syncobj *a = syncobj_create(), *b = syncobj_create();
    struct sync_fence *fa, *fb;
    struct sync_wait_one of[2] = {{.obj = syncobj_get(a)}, {.obj = syncobj_get(b)}};
    struct sync_wait w = {of, 2, SYNC_WAIT_ALL, UINT32_MAX, false};
    KTEST_CHECK(sync_wait_look(&w) == KERR_INVAL); /* nothing submitted */
    w.flags |= SYNC_WAIT_FOR_SUBMIT;
    KTEST_CHECK(sync_wait_look(&w) == 0);
    fa = submit(a, 0);
    fb = submit(b, 0);
    KTEST_CHECK(sync_wait_look(&w) == 0);
    sync_fence_signal(fb);
    KTEST_CHECK(sync_wait_look(&w) == 0);
    w.flags &= ~SYNC_WAIT_ALL;
    KTEST_CHECK(sync_wait_look(&w) == 1 && w.first == 1);
    w.flags |= SYNC_WAIT_ALL;
    w.first = UINT32_MAX;
    sync_fence_signal(fa);
    KTEST_CHECK(sync_wait_look(&w) == 1 && w.first == UINT32_MAX); /* as Linux: not known */
    w.looked = false;
    KTEST_CHECK(sync_wait_look(&w) == 1 && w.first == 0); /* done at the first look */
    sync_wait_end(&w);
    sync_fence_put(fa);
    sync_fence_put(fb);
    syncobj_put(a);
    syncobj_put(b);
    KTEST_CHECK(live == 0);
}

static void waiting_for_a_submission_only(void) {
    struct syncobj *s = syncobj_create();
    struct sync_wait_one of[1] = {{.obj = syncobj_get(s), .point = 3}};
    struct sync_wait w = {of, 1, SYNC_WAIT_AVAILABLE, UINT32_MAX, false};
    sync_fence_put(submit(s, 2));
    KTEST_CHECK(sync_wait_look(&w) == 0);
    sync_fence_put(submit(s, 3));
    KTEST_CHECK(sync_wait_look(&w) == 1 && syncobj_reached(s) == 0);
    sync_wait_end(&w);
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

/* What a fence still waits for, each once, and who signals it. */
static void leaves_and_their_owners(void) {
    static struct sync_fence *of[SYNC_LEAVES_MAX];
    struct syncobj *s = syncobj_create();
    struct sync_fence *a = submit(s, 1), *b = submit(s, 2), *f = NULL;
    int owner;
    sync_fence_set_owner(a, &owner);
    KTEST_CHECK(syncobj_add_point(s, a, 3) == KERR_OK && syncobj_find(s, 0, &f) == KERR_OK);
    KTEST_CHECK(sync_fence_leaves(f, of) == 2); /* a is in it twice */
    for (int i = 0; i < 2; i++) {
        KTEST_CHECK((sync_fence_owner(of[i]) == &owner) == (of[i] == a));
        sync_fence_put(of[i]);
    }
    sync_fence_signal(a);
    KTEST_CHECK(sync_fence_owner(a) == NULL && sync_fence_leaves(f, of) == 1 && of[0] == b);
    sync_fence_put(of[0]);
    sync_fence_signal(b);
    KTEST_CHECK(sync_fence_leaves(f, of) == 0 && sync_fence_leaves(NULL, of) == 0);
    sync_fence_put(f);
    sync_fence_put(a);
    sync_fence_put(b);
    syncobj_put(s);
    KTEST_CHECK(live == 0);
}

int main(void) {
    sync_init(&ports);
    KTEST_RUN(a_binary_object);
    KTEST_RUN(leaves_and_their_owners);
    KTEST_RUN(a_timeline_is_reached_in_order);
    KTEST_RUN(a_timeline_moved_into_itself);
    KTEST_RUN(many_fences_in_one_point);
    KTEST_RUN(the_worst_timeline);
    KTEST_RUN(no_memory_changes_nothing);
    KTEST_RUN(waiting);
    KTEST_RUN(waiting_for_a_submission_only);
    return ktest_failures();
}
