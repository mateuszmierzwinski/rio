/* sigrules — two questions about signals that need no machine (plan B2.3).
 *
 * **What a signal does by default.** Most end the process; a few are news
 * rather than orders (a child changed, the window was resized, urgent data
 * came) and do nothing. Treating those as fatal killed a program for being
 * told its terminal had a new size.
 *
 * **Which interrupted calls go on** after a handler installed with
 * SA_RESTART: the ones that wait for data or for a child. The ones that wait
 * for *time* never do, with or without the flag: sleeping the whole time
 * again would be wrong, so the program is told and decides (signal(7)).
 *
 * Pure, host-tested (sigrules_test). Numbers are Linux's riscv64 ones.
 */
#ifndef MINIKERN_CORE_SIGRULES_H
#define MINIKERN_CORE_SIGRULES_H

#include <stdbool.h>
#include <stdint.h>

/* Where a pending signal came from, as `siginfo` tells the handler: its
 * code, and the value the code gives a meaning to (a fault's address, or the
 * sender's pid and uid). */
struct sig_origin {
    int32_t code;
    int32_t status; /* SIGCHLD: how the child ended, the exit code or the signal */
    uint64_t value;
};
#define SIG_REALTIME_FIRST 32u
#define SIG_REALTIMES 33u /* 32 to 64: each one sent is one delivered */
#define SIG_ORIGINS 65u /* one per signal number; signal.c checks it is SIG_COUNT */

/* Whether signo's default action is to do nothing. */
bool sig_ignored_by_default(uint32_t signo);

/* Whether system call nr, ended by a signal, is made again. has_timeout is
 * asked of `futex` only: a wait with a deadline is a wait for time. */
bool sig_call_restarts(uint64_t nr, bool has_timeout);

#endif
