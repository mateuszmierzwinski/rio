/* sigperm — see sigperm.h. */
#include "core/sigperm.h"

bool sig_permitted(const struct sig_sender *from, const struct sig_target *to, bool is_cont) {
    if (from->cap_kill || (is_cont && from->sid == to->sid)) {
        return true;
    }
    return from->uid == to->uid || from->uid == to->suid || from->euid == to->uid ||
           from->euid == to->suid;
}
