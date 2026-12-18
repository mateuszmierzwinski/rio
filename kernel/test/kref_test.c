/* The reference count (core/kref.h, plan C0.5): release exactly once, and
 * the two misuses that become use-after-free (a wrap to 0, a double put)
 * refused and counted instead. */
#include "core/kref.h"
#include "ktest.h"

static int released;

static void release(struct kref *r) {
    (void)r;
    released++;
}

static void release_runs_once_at_zero(void) {
    struct kref r;
    released = 0;
    kref_init(&r);
    KTEST_CHECK(kref_read(&r) == 1);
    KTEST_CHECK(kref_get(&r) && kref_read(&r) == 2);
    KTEST_CHECK(!kref_put(&r, release) && released == 0);
    KTEST_CHECK(kref_put(&r, release) && released == 1);
}

static void a_double_put_is_counted_not_freed(void) {
    struct kref r;
    released = 0;
    kref_init(&r);
    uint64_t before = kref_misuse();
    KTEST_CHECK(kref_put(&r, release));
    KTEST_CHECK(!kref_put(&r, release));
    KTEST_CHECK(released == 1 && kref_misuse() == before + 1);
}

static void the_ceiling_refuses_instead_of_wrapping(void) {
    struct kref r = {KREF_MAX - 1u};
    uint64_t before = kref_misuse();
    KTEST_CHECK(kref_get(&r) && kref_read(&r) == KREF_MAX);
    KTEST_CHECK(!kref_get(&r) && kref_read(&r) == KREF_MAX);
    KTEST_CHECK(kref_misuse() == before + 1);
}

static void a_released_object_cannot_be_revived(void) {
    struct kref r;
    kref_init(&r);
    kref_put(&r, NULL);
    uint64_t before = kref_misuse();
    KTEST_CHECK(!kref_get(&r) && kref_read(&r) == 0);
    KTEST_CHECK(kref_misuse() == before + 1);
}

int main(void) {
    KTEST_RUN(release_runs_once_at_zero);
    KTEST_RUN(a_double_put_is_counted_not_freed);
    KTEST_RUN(the_ceiling_refuses_instead_of_wrapping);
    KTEST_RUN(a_released_object_cannot_be_revived);
    return ktest_failures();
}
