/* A port's queue (core/portq.h): order, accounting, and every handle given back. */
#include "core/portq.h"

#include <stdlib.h>
#include <string.h>

#include "core/errno.h"
#include "ktest.h"

static int records, let_go_count;
static int handle_refs[64];

static void *take(uint32_t bytes) {
    records++;
    return malloc(bytes);
}

static void give(void *p) {
    records--;
    free(p);
}

static void let_go(void *h) {
    handle_refs[(int *)h - handle_refs]--;
    let_go_count++;
}

static const struct portq_ports ports = {.alloc = take, .release = give, .let_go = let_go};

static struct portq_message *message(uint32_t code, const char *text) {
    struct portq_message *m = portq_new(&ports, code, (uint32_t)strlen(text));
    memcpy(m->data, text, m->bytes);
    return m;
}

static void test_messages_come_out_in_order(void) {
    struct portq q;
    struct portq_message *m;
    portq_init(&q);
    KTEST_CHECK(portq_peek(&q) == NULL && portq_pop(&q) == NULL);
    KTEST_CHECK(portq_push(&q, message(1, "one")) == 0 && portq_push(&q, message(2, "two!")) == 0);
    KTEST_CHECK(q.messages == 2u && q.bytes == 7u + 2u * PORTQ_OVERHEAD);
    KTEST_CHECK(portq_peek(&q)->code == 1u && q.messages == 2u);
    m = portq_pop(&q);
    KTEST_CHECK(m->code == 1u && m->bytes == 3u && memcmp(m->data, "one", 3) == 0);
    portq_free(&ports, m);
    KTEST_CHECK(portq_push(&q, message(3, "")) == 0);
    m = portq_pop(&q);
    KTEST_CHECK(m->code == 2u && memcmp(m->data, "two!", 4) == 0);
    portq_free(&ports, m);
    m = portq_pop(&q);
    KTEST_CHECK(m->code == 3u && m->bytes == 0u && q.messages == 0u && q.bytes == 0u);
    portq_free(&ports, m);
    KTEST_CHECK(q.head == NULL && q.tail == NULL && records == 0);
}

static void test_handles_travel_with_their_message(void) {
    struct portq q;
    struct portq_message *m = message(7, "fd");
    portq_init(&q);
    handle_refs[0] = 1, handle_refs[1] = 1;
    KTEST_CHECK(portq_add_handle(m, &handle_refs[0]) == 0 && portq_add_handle(m, &handle_refs[1]) == 0);
    KTEST_CHECK(portq_push(&q, m) == 0);
    m = portq_pop(&q);
    KTEST_CHECK(m->handles == 2u && m->handle[0] == &handle_refs[0] && m->handle[1] == &handle_refs[1]);
    m->handles = 0; /* received: the receiver took both */
    portq_free(&ports, m);
    KTEST_CHECK(handle_refs[0] == 1 && handle_refs[1] == 1 && let_go_count == 0 && records == 0);
}

static void test_the_limits(void) {
    KTEST_CHECK(portq_check(PORTQ_MESSAGE_BYTES_MAX, PORTQ_HANDLES_MAX) == 0);
    KTEST_CHECK(portq_check(PORTQ_MESSAGE_BYTES_MAX + 1u, 0) == KERR_MSGSIZE);
    KTEST_CHECK(portq_check(0, PORTQ_HANDLES_MAX + 1u) == KERR_MSGSIZE);
    KTEST_CHECK(PORTQ_MESSAGES_MAX == 128u && PORTQ_BYTES_MAX == 2u * 1024u * 1024u);
    KTEST_CHECK(PORTQ_MESSAGE_BYTES_MAX == 65536u && PORTQ_HANDLES_MAX == 28u);
}

static void test_a_full_queue_refuses_and_keeps_the_message(void) {
    struct portq q;
    struct portq_message *m;
    portq_init(&q);
    for (uint32_t i = 0; i < PORTQ_MESSAGES_MAX; i++) {
        KTEST_CHECK(portq_push(&q, message(i, "x")) == 0);
    }
    m = message(999, "y");
    KTEST_CHECK(!portq_has_room(&q, 1) && portq_push(&q, m) == KERR_AGAIN && q.messages == PORTQ_MESSAGES_MAX);
    KTEST_CHECK(m->code == 999u && m->next == NULL);
    portq_free(&ports, portq_pop(&q));
    KTEST_CHECK(portq_push(&q, m) == 0 && q.tail == m);
    portq_clear(&q, &ports);
    KTEST_CHECK(records == 0 && q.messages == 0 && q.bytes == 0 && q.head == NULL && q.tail == NULL);
}

static void test_a_message_given_back_is_first_again(void) {
    struct portq q;
    struct portq_message *m;
    portq_init(&q);
    m = message(1, "a");
    portq_return(&q, m); /* into an empty queue */
    KTEST_CHECK(q.head == m && q.tail == m && q.messages == 1u && q.bytes == portq_charge(m));
    KTEST_CHECK(portq_push(&q, message(2, "bb")) == 0);
    m = portq_pop(&q);
    portq_return(&q, m);
    KTEST_CHECK(portq_peek(&q)->code == 1u && q.tail->code == 2u && q.messages == 2u);
    KTEST_CHECK(q.bytes == 3u + 2u * PORTQ_OVERHEAD && portq_charge(q.tail) == 2u + PORTQ_OVERHEAD);
    portq_clear(&q, &ports);
    KTEST_CHECK(records == 0);
}

int main(void) {
    KTEST_RUN(test_messages_come_out_in_order);
    KTEST_RUN(test_handles_travel_with_their_message);
    KTEST_RUN(test_the_limits);
    KTEST_RUN(test_a_full_queue_refuses_and_keeps_the_message);
    KTEST_RUN(test_a_message_given_back_is_first_again);
    return ktest_failures();
}
