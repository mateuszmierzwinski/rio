/* membership — whether the running process is the program a policy member
 * names (plan X1.4, docs/kernel/shared-areas.md §3; used by named areas and
 * by named ports, plan X1.3).
 *
 * Enclave-like, with no TPM to vouch for it: the caller's executable path is
 * the member's; the file is what it started from (the same inode and size),
 * owned by root and not writable by group or others, so only root can change
 * it; and a measured member's file has the SHA-256 the policy names (taken at
 * the first ask, kept per inode until the policy is written again). */
#ifndef MINIKERN_KERNEL_MEMBERSHIP_H
#define MINIKERN_KERNEL_MEMBERSHIP_H

#include <stdbool.h>

#include "core/areapolicy.h"

struct uproc;

/* Whether p is the program m names, as above. Under the kernel lock; may read
 * the file (the first time a measured member is asked). */
bool membership_holds(const struct uproc *p, const struct areapolicy_member *m);

/* Every kept measurement forgotten: called when a policy line is written. */
void membership_forget(void);

#endif
