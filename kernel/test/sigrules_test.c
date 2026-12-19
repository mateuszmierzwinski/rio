/* Default actions and restarted calls (core/sigrules.h). */
#include "core/sigrules.h"

#include "ktest.h"

static void news_is_ignored_and_orders_are_not(void) {
    KTEST_CHECK(sig_ignored_by_default(17) && sig_ignored_by_default(23) && sig_ignored_by_default(28));
    KTEST_CHECK(!sig_ignored_by_default(2) && !sig_ignored_by_default(9) && !sig_ignored_by_default(15));
    KTEST_CHECK(!sig_ignored_by_default(0) && !sig_ignored_by_default(64));
}

static void data_waits_go_on(void) {
    KTEST_CHECK(sig_call_restarts(63, false) && sig_call_restarts(64, false)); /* read, write */
    KTEST_CHECK(sig_call_restarts(260, false) && sig_call_restarts(242, false)); /* wait4, accept4 */
    KTEST_CHECK(sig_call_restarts(98, false)); /* a futex wait with no deadline */
}

static void time_waits_never_do(void) {
    KTEST_CHECK(!sig_call_restarts(98, true));
    KTEST_CHECK(!sig_call_restarts(101, false) && !sig_call_restarts(115, false)); /* the sleeps */
    KTEST_CHECK(!sig_call_restarts(73, false) && !sig_call_restarts(72, false));   /* ppoll, pselect6 */
    KTEST_CHECK(!sig_call_restarts(22, false));                                    /* epoll_pwait */
    KTEST_CHECK(!sig_call_restarts(133, false) && !sig_call_restarts(137, false)); /* sigsuspend, sigtimedwait */
    KTEST_CHECK(!sig_call_restarts(139, false) && !sig_call_restarts(221, false)); /* sigreturn, execve */
}

int main(void) {
    KTEST_RUN(news_is_ignored_and_orders_are_not);
    KTEST_RUN(data_waits_go_on);
    KTEST_RUN(time_waits_never_do);
    return ktest_failures();
}
