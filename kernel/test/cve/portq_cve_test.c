/* A port's queue from an attacker's side (plan X1.3, docs/kernel/ports.md §5).
 * The class: kernel memory without bound from a sender nobody reads (message
 * queues, binder's async buffers, SCM_RIGHTS queued on a socket nobody
 * reads), and descriptor reference leaks or double puts when queued handles
 * are thrown away (Linux's unix_gc bugs, CVE-2021-0920, CVE-2022-2602). Each
 * case asserts a refusal or an exact count of references. */
#include "core/portq.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static long live_records, peak_bytes;
static int refs[PORTQ_HANDLES_MAX];
static int let_go_calls;

static void *take(uint32_t bytes) {
    live_records++;
    peak_bytes = bytes > peak_bytes ? bytes : peak_bytes;
    return malloc(bytes);
}

static void give(void *p) {
    live_records--;
    free(p);
}

static void let_go(void *h) {
    ((int *)h)[0]--;
    let_go_calls++;
}

static const struct portq_ports ports = {.alloc = take, .release = give, .let_go = let_go};

/* A sender that never stops: the queue refuses at 128 messages, whatever
 * their size, and at 2 MiB, whatever their number. */
static void test_a_flood_is_bounded(void) {
    struct portq q;
    uint32_t taken = 0;
    portq_init(&q);
    for (uint32_t i = 0; i < 100000u; i++) {
        struct portq_message *m = portq_new(&ports, i, 0);
        if (portq_push(&q, m) != 0) {
            portq_free(&ports, m);
        } else {
            taken++;
        }
    }
    KTEST_CHECK(taken == PORTQ_MESSAGES_MAX && live_records == (long)PORTQ_MESSAGES_MAX);
    portq_clear(&q, &ports);
    for (uint32_t i = 0, refused = 0; refused < 10u; i++) {
        struct portq_message *m = portq_new(&ports, i, PORTQ_MESSAGE_BYTES_MAX);
        refused += portq_push(&q, m) != 0 ? 1u : 0u;
        if (q.tail != m) {
            portq_free(&ports, m);
        }
    }
    KTEST_CHECK(q.bytes <= PORTQ_BYTES_MAX && q.messages == PORTQ_BYTES_MAX / (PORTQ_MESSAGE_BYTES_MAX + PORTQ_OVERHEAD));
    portq_clear(&q, &ports);
    KTEST_CHECK(live_records == 0);
}

/* Sizes past the limits never reach the allocator: no 4 GiB record from a
 * length that wrapped. */
static void test_oversized_messages_are_refused_before_memory(void) {
    static const uint32_t bad[] = {PORTQ_MESSAGE_BYTES_MAX + 1u, 0x7fffffffu, 0xffffffffu, 0xffffffffu - 40u};
    peak_bytes = 0;
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        KTEST_CHECK(portq_new(&ports, 0, bad[i]) == NULL);
        KTEST_CHECK(portq_check(bad[i], 0) == KERR_MSGSIZE);
    }
    KTEST_CHECK(peak_bytes == 0 && live_records == 0);
    KTEST_CHECK(portq_check(0, 29) == KERR_MSGSIZE && portq_check(0, 0xffffffffu) == KERR_MSGSIZE);
}

/* A 29th handle is refused and stays the caller's; every handle a thrown-away
 * message held is given back exactly once. */
static void test_handles_are_given_back_once(void) {
    struct portq q;
    struct portq_message *m = portq_new(&ports, 1, 8);
    int extra = 1;
    portq_init(&q);
    for (int i = 0; i < (int)PORTQ_HANDLES_MAX; i++) {
        refs[i] = 1;
        KTEST_CHECK(portq_add_handle(m, &refs[i]) == 0);
    }
    KTEST_CHECK(portq_add_handle(m, &extra) == KERR_MSGSIZE && m->handles == PORTQ_HANDLES_MAX);
    KTEST_CHECK(portq_push(&q, m) == 0);
    let_go_calls = 0;
    portq_clear(&q, &ports);
    KTEST_CHECK(let_go_calls == (int)PORTQ_HANDLES_MAX && extra == 1 && live_records == 0);
    for (int i = 0; i < (int)PORTQ_HANDLES_MAX; i++) {
        KTEST_CHECK(refs[i] == 0);
    }
    portq_clear(&q, &ports); /* a second clear finds nothing to give again */
    KTEST_CHECK(let_go_calls == (int)PORTQ_HANDLES_MAX);
}

/* A refused push leaves the queue as it was, and the message's handles the
 * sender's to give back: nothing is half queued. */
static void test_a_refused_push_changes_nothing(void) {
    struct portq q;
    struct portq_message *m;
    portq_init(&q);
    q.messages = PORTQ_MESSAGES_MAX;
    m = portq_new(&ports, 5, 1);
    refs[0] = 1;
    (void)portq_add_handle(m, &refs[0]);
    KTEST_CHECK(portq_push(&q, m) == KERR_AGAIN && q.head == NULL && q.bytes == 0);
    portq_free(&ports, m);
    KTEST_CHECK(refs[0] == 0 && live_records == 0);
}

int main(void) {
    KTEST_RUN(test_a_flood_is_bounded);
    KTEST_RUN(test_oversized_messages_are_refused_before_memory);
    KTEST_RUN(test_handles_are_given_back_once);
    KTEST_RUN(test_a_refused_push_changes_nothing);
    return ktest_failures();
}
