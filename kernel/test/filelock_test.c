/* Whole-file locks (flock), on the host. */
#include "core/filelock.h"

#include "core/errno.h"
#include "ktest.h"

#define FILE_A 11u
#define FILE_B 12u
#define ONE 0x1000u
#define TWO 0x2000u
#define THREE 0x3000u

static void test_many_share_and_one_excludes(void) {
    filelock_reset();
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_SHARED) == KERR_OK);
    KTEST_CHECK(filelock_take(FILE_A, TWO, FILELOCK_SHARED) == KERR_OK);
    KTEST_CHECK(filelock_take(FILE_A, THREE, FILELOCK_EXCLUSIVE) == KERR_AGAIN);
    KTEST_CHECK(filelock_take(FILE_B, THREE, FILELOCK_EXCLUSIVE) == KERR_OK); /* another file */
    KTEST_CHECK(filelock_take(FILE_B, ONE, FILELOCK_SHARED) == KERR_AGAIN);
    KTEST_CHECK(filelock_count() == 3);
    filelock_drop(FILE_A, ONE);
    filelock_drop(FILE_A, TWO);
    KTEST_CHECK(filelock_take(FILE_A, THREE, FILELOCK_EXCLUSIVE) == KERR_OK);
}

static void test_a_holder_changes_its_own_lock(void) {
    filelock_reset();
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_SHARED) == KERR_OK);
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_EXCLUSIVE) == KERR_OK); /* alone: upgraded */
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_EXCLUSIVE) == KERR_OK); /* again: the same lock */
    KTEST_CHECK(filelock_count() == 1);
    KTEST_CHECK(filelock_take(FILE_A, TWO, FILELOCK_SHARED) == KERR_AGAIN);
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_SHARED) == KERR_OK); /* downgraded */
    KTEST_CHECK(filelock_take(FILE_A, TWO, FILELOCK_SHARED) == KERR_OK);
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_EXCLUSIVE) == KERR_AGAIN); /* refused... */
    KTEST_CHECK(filelock_take(FILE_A, THREE, FILELOCK_EXCLUSIVE) == KERR_AGAIN); /* ...and still held shared */
    KTEST_CHECK(filelock_count() == 2);
}

static void test_a_description_that_goes_takes_its_locks(void) {
    filelock_reset();
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_EXCLUSIVE) == KERR_OK);
    KTEST_CHECK(filelock_take(FILE_B, ONE, FILELOCK_EXCLUSIVE) == KERR_OK);
    filelock_drop_owner(ONE);
    KTEST_CHECK(filelock_count() == 0);
    KTEST_CHECK(filelock_take(FILE_A, TWO, FILELOCK_EXCLUSIVE) == KERR_OK);
    filelock_drop(FILE_B, TWO); /* one it does not hold: nothing */
    filelock_drop_owner(THREE);
    KTEST_CHECK(filelock_count() == 1);
}

static void test_what_is_refused(void) {
    filelock_reset();
    KTEST_CHECK(filelock_take(FILE_A, ONE, 0) == KERR_INVAL);
    KTEST_CHECK(filelock_take(FILE_A, ONE, 3) == KERR_INVAL);
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        KTEST_CHECK(filelock_take(100u + i, ONE, FILELOCK_EXCLUSIVE) == KERR_OK);
    }
    KTEST_CHECK(filelock_take(FILE_A, ONE, FILELOCK_SHARED) == KERR_NOLCK);
    KTEST_CHECK(filelock_take(100u, ONE, FILELOCK_SHARED) == KERR_OK); /* one it holds is changed in place */
    KTEST_CHECK(filelock_count() == FILELOCK_MAX);
}

int main(void) {
    KTEST_RUN(test_many_share_and_one_excludes);
    KTEST_RUN(test_a_holder_changes_its_own_lock);
    KTEST_RUN(test_a_description_that_goes_takes_its_locks);
    KTEST_RUN(test_what_is_refused);
    return ktest_failures();
}
