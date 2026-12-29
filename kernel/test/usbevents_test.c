#include "core/usbevents.h"

#include "ktest.h"

static struct usbevent an_event(uint32_t type, uint32_t slot, uint32_t endpoint, uint64_t parameter) {
    return (struct usbevent){.parameter = parameter, .control = type << 10 | endpoint << 16 | slot << 24};
}

static void test_a_wait_knows_its_own_event(void) {
    struct usbevents_wanted control = {USBEVENTS_TRANSFER, 2, 1}, command = {USBEVENTS_COMMAND, 0, 0};
    struct usbevent mine = an_event(USBEVENTS_TRANSFER, 2, 1, 0), mouse = an_event(USBEVENTS_TRANSFER, 2, 3, 0);
    struct usbevent other = an_event(USBEVENTS_TRANSFER, 3, 1, 0), done = an_event(USBEVENTS_COMMAND, 7, 9, 0);
    struct usbevent port = an_event(USBEVENTS_PORT, 0, 0, 5ull << 24);
    KTEST_CHECK(usbevents_is(&mine, &control));
    KTEST_CHECK(!usbevents_is(&mouse, &control)); /* the same device's interrupt endpoint: a report, not the answer */
    KTEST_CHECK(!usbevents_is(&other, &control) && !usbevents_is(&done, &control) && !usbevents_is(&port, &control));
    KTEST_CHECK(usbevents_is(&done, &command)); /* whatever slot the completion names */
    KTEST_CHECK(!usbevents_is(&mine, &command) && !usbevents_is(&port, &command));
}

static void test_what_is_worth_keeping(void) {
    struct usbevent report = an_event(USBEVENTS_TRANSFER, 2, 3, 0), port = an_event(USBEVENTS_PORT, 0, 0, 0);
    struct usbevent stray = an_event(USBEVENTS_COMMAND, 0, 0, 0), odd = an_event(37, 0, 0, 0);
    KTEST_CHECK(usbevents_worth_keeping(&report) && usbevents_worth_keeping(&port));
    KTEST_CHECK(!usbevents_worth_keeping(&stray) && !usbevents_worth_keeping(&odd));
}

static struct usbevents q;

static void test_kept_events_come_back_in_order(void) {
    struct usbevent out;
    usbevents_forget(&q);
    q.lost = 0;
    KTEST_CHECK(!usbevents_take(&q, &out));
    for (uint32_t round = 0; round < 3u; round++) { /* round the ring's end more than once */
        for (uint64_t i = 0; i < 40u; i++) {
            struct usbevent e = an_event(USBEVENTS_TRANSFER, 1, 3, round * 100u + i);
            usbevents_keep(&q, &e);
        }
        for (uint64_t i = 0; i < 40u; i++) {
            KTEST_CHECK(usbevents_take(&q, &out) && out.parameter == round * 100u + i);
        }
        KTEST_CHECK(!usbevents_take(&q, &out));
    }
    KTEST_CHECK(q.lost == 0u);
}

static void test_a_full_room_loses_the_newest_and_counts_it(void) {
    struct usbevent out;
    usbevents_forget(&q);
    q.lost = 0;
    for (uint64_t i = 0; i < USBEVENTS_KEPT + 5u; i++) {
        struct usbevent e = an_event(USBEVENTS_PORT, 0, 0, i);
        usbevents_keep(&q, &e);
    }
    KTEST_CHECK(q.count == USBEVENTS_KEPT && q.lost == 5u);
    KTEST_CHECK(usbevents_take(&q, &out) && out.parameter == 0u); /* the oldest are the ones kept */
    usbevents_forget(&q);
    KTEST_CHECK(!usbevents_take(&q, &out));
}

static void test_a_wanted_event_is_taken_from_among_the_kept(void) {
    struct usbevents_wanted bulk_in = {USBEVENTS_TRANSFER, 2, 5};
    struct usbevent out;
    usbevents_forget(&q);
    for (uint64_t i = 0; i < 6u; i++) {
        struct usbevent e = an_event(USBEVENTS_TRANSFER, 2, i == 2u || i == 4u ? 5 : 3, i);
        usbevents_keep(&q, &e);
    }
    KTEST_CHECK(usbevents_take_wanted(&q, &bulk_in, &out) && out.parameter == 2u); /* the older of the two */
    KTEST_CHECK(usbevents_take_wanted(&q, &bulk_in, &out) && out.parameter == 4u);
    KTEST_CHECK(!usbevents_take_wanted(&q, &bulk_in, &out));
    for (uint64_t want = 0; want < 6u; want++) { /* the others are still there, in their order */
        if (want != 2u && want != 4u) {
            KTEST_CHECK(usbevents_take(&q, &out) && out.parameter == want);
        }
    }
    KTEST_CHECK(!usbevents_take(&q, &out));
}

int main(void) {
    KTEST_RUN(test_a_wanted_event_is_taken_from_among_the_kept);
    KTEST_RUN(test_a_full_room_loses_the_newest_and_counts_it);
    KTEST_RUN(test_a_wait_knows_its_own_event);
    KTEST_RUN(test_kept_events_come_back_in_order);
    KTEST_RUN(test_what_is_worth_keeping);
    return ktest_failures();
}
