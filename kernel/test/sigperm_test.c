/* Who may signal whom (core/sigperm.h). */
#include "core/sigperm.h"

#include "ktest.h"

#define ALICE 1000u
#define BOB 1001u

static const struct sig_sender alice = {.uid = ALICE, .euid = ALICE, .sid = 10};

static void another_users_process_is_out_of_reach(void) {
    const struct sig_target root = {.uid = 0, .suid = 0, .sid = 1}, bob = {.uid = BOB, .suid = BOB, .sid = 20};
    KTEST_CHECK(!sig_permitted(&alice, &root, false));
    KTEST_CHECK(!sig_permitted(&alice, &bob, false));
    KTEST_CHECK(!sig_permitted(&alice, &bob, true)); /* SIGCONT, but another session */
}

static void ones_own_and_cap_kill(void) {
    const struct sig_target own = {.uid = ALICE, .suid = ALICE, .sid = 99}, root = {0, 0, 1};
    const struct sig_sender killer = {.uid = ALICE, .euid = ALICE, .sid = 10, .cap_kill = true};
    const struct sig_sender root_without_cap = {.uid = 0, .euid = 0, .sid = 1};
    KTEST_CHECK(sig_permitted(&alice, &own, false));
    KTEST_CHECK(sig_permitted(&killer, &root, false));
    KTEST_CHECK(!sig_permitted(&root_without_cap, &own, false)); /* the capability, not the number */
}

static void set_user_programs(void) {
    const struct sig_target started_by_alice = {.uid = ALICE, .suid = 0, .sid = 10};
    const struct sig_target saved_alice = {.uid = BOB, .suid = ALICE, .sid = 20};
    const struct sig_sender as_bob = {.uid = ALICE, .euid = BOB, .sid = 10};
    const struct sig_target bob = {.uid = BOB, .suid = BOB, .sid = 20};
    KTEST_CHECK(sig_permitted(&alice, &started_by_alice, false));
    KTEST_CHECK(sig_permitted(&alice, &saved_alice, false));
    KTEST_CHECK(sig_permitted(&as_bob, &bob, false));
}

static void sigcont_reaches_the_session(void) {
    const struct sig_target root_job = {.uid = 0, .suid = 0, .sid = 10};
    KTEST_CHECK(sig_permitted(&alice, &root_job, true));
    KTEST_CHECK(!sig_permitted(&alice, &root_job, false));
}

int main(void) {
    KTEST_RUN(another_users_process_is_out_of_reach);
    KTEST_RUN(ones_own_and_cap_kill);
    KTEST_RUN(set_user_programs);
    KTEST_RUN(sigcont_reaches_the_session);
    return ktest_failures();
}
