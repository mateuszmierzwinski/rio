/* sigperm — who may signal whom (plan B2.3; kill(2), Linux's rule).
 *
 * `kill`, `tkill` and `tgkill` asked nothing until 2026-12-19: any user could
 * end any process, root's services included. The rule is one function so the
 * three cannot disagree:
 *   - a holder of CAP_KILL may signal anyone;
 *   - otherwise the sender's real or effective user must equal the target's
 *     real or **saved** user. The target's effective one is deliberately not
 *     looked at: a set-user program would otherwise be open to the user it is
 *     running as, and closed to the user who started it;
 *   - SIGCONT may go to any process of the sender's own session, which is how
 *     a shell continues a job that changed its user.
 * A process may always signal itself (its ids match by construction).
 *
 * Pure, host-tested (sigperm_test).
 */
#ifndef MINIKERN_CORE_SIGPERM_H
#define MINIKERN_CORE_SIGPERM_H

#include <stdbool.h>
#include <stdint.h>

struct sig_sender {
    uint32_t uid;
    uint32_t euid;
    uint32_t sid;
    bool cap_kill;
};

struct sig_target {
    uint32_t uid;
    uint32_t suid;
    uint32_t sid;
};

/* Whether from may send to the target a signal that is (or is not) SIGCONT. */
bool sig_permitted(const struct sig_sender *from, const struct sig_target *to, bool is_cont);

#endif
