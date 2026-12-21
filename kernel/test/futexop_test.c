/* Decoding a futex operation (core/futexop.h, plan B2.2). */
#include "core/futexop.h"

#include "core/errno.h"
#include "ktest.h"

static struct futex_request r;

static void waits_differ_in_how_they_read_the_timeout(void) {
    KTEST_CHECK(futex_decode(0, 0, &r) == KERR_OK);
    KTEST_CHECK(r.kind == FUTEX_DO_WAIT && !r.absolute && !r.realtime && r.bits == FUTEX_BITSET_ANY);
    KTEST_CHECK(futex_decode(9, 0x10, &r) == KERR_OK);
    KTEST_CHECK(r.kind == FUTEX_DO_WAIT && r.absolute && !r.realtime && r.bits == 0x10);
    KTEST_CHECK(futex_decode(9u | FUTEX_FLAG_REALTIME, 1, &r) == KERR_OK && r.realtime);
    /* glibc's and Go's relative wait may carry the flag: still a duration. */
    KTEST_CHECK(futex_decode(0u | FUTEX_FLAG_REALTIME, 0, &r) == KERR_OK && !r.absolute);
}

/* The private flag changes the command nothing; it is kept as `shared`
 * (absent), which only a futex in a shared area's mapping uses (X1.4). */
static void the_private_flag_changes_nothing(void) {
    for (uint32_t cmd = 0; cmd <= 10u; cmd++) {
        struct futex_request a, b;
        int plain = futex_decode(cmd, 7, &a);
        KTEST_CHECK(futex_decode(cmd | FUTEX_FLAG_PRIVATE, 7, &b) == plain);
        KTEST_CHECK(plain != KERR_OK || (a.kind == b.kind && a.bits == b.bits && a.compare == b.compare));
        KTEST_CHECK(plain != KERR_OK || (a.shared && !b.shared));
    }
}

static void requeues_and_wakes(void) {
    KTEST_CHECK(futex_decode(3, 0, &r) == KERR_OK && r.kind == FUTEX_DO_REQUEUE && !r.compare);
    KTEST_CHECK(futex_decode(4, 0, &r) == KERR_OK && r.kind == FUTEX_DO_REQUEUE && r.compare);
    KTEST_CHECK(futex_decode(1, 0, &r) == KERR_OK && r.kind == FUTEX_DO_WAKE);
    KTEST_CHECK(r.bits == FUTEX_BITSET_ANY); /* the sixth argument is not read */
    KTEST_CHECK(futex_decode(10, 4, &r) == KERR_OK && r.kind == FUTEX_DO_WAKE && r.bits == 4);
}

static void refusals(void) {
    KTEST_CHECK(futex_decode(9, 0, &r) == KERR_INVAL);  /* waits for nothing */
    KTEST_CHECK(futex_decode(10, 0, &r) == KERR_INVAL); /* wakes nobody */
    KTEST_CHECK(futex_decode(2, 0, &r) == KERR_NOSYS);  /* FUTEX_FD, gone */
    KTEST_CHECK(futex_decode(6, 0, &r) == KERR_NOSYS);  /* LOCK_PI */
    KTEST_CHECK(futex_decode(0xffffffffu, 1, &r) == KERR_NOSYS);
    KTEST_CHECK(futex_decode(1u | FUTEX_FLAG_REALTIME, 0, &r) == KERR_NOSYS);
    KTEST_CHECK(futex_counts_valid(0, 0x7fffffffu));
    KTEST_CHECK(!futex_counts_valid(0xffffffffu, 0) && !futex_counts_valid(0, 0x80000000u));
    KTEST_CHECK(futex_address_valid(0x1000) && !futex_address_valid(0x1002) && !futex_address_valid(0));
}

int main(void) {
    KTEST_RUN(waits_differ_in_how_they_read_the_timeout);
    KTEST_RUN(the_private_flag_changes_nothing);
    KTEST_RUN(requeues_and_wakes);
    KTEST_RUN(refusals);
    return ktest_failures();
}
