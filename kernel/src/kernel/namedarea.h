/* namedarea — named shared areas (plan X1.4, docs/kernel/shared-areas.md).
 *
 * Programs meet at a name: `/dev/area/<name>`, opened and mapped. The kernel
 * owns each named area from the loading of its policy line until the line is
 * dropped and the last mapping goes, and decides who may attach by what they
 * executed, enclave-like, with no TPM to vouch for it:
 *   - the caller's executable path must be a member's;
 *   - the file must be what it started from (the same inode and size), owned
 *     by root and not writable by group or others, so only root can change it;
 *   - a measured member's file must have the SHA-256 the policy names (taken at
 *     the first attach, kept per inode).
 * A read-only member opens O_RDONLY only, and its mapping cannot write.
 *
 * The policy is written by root, a line a write, to `/dev/area-policy`
 * (core/areapolicy.h's grammar); `/proc/areas` lists what is there. A
 * `/proc` file takes 64 bytes a write, and a line may be kilobytes: so a
 * device, buffered on the heap. */
#ifndef MINIKERN_KERNEL_NAMEDAREA_H
#define MINIKERN_KERNEL_NAMEDAREA_H

#include <stdint.h>

#define NAMEDAREA_MAX 16u
#define NAMEDAREA_LINE_MAX 8192u

/* `/dev/area-policy` and `/proc/areas`. */
int namedarea_install(void);

/* One policy line, as /dev/area-policy applies it: for the boot's own lines
 * and the tests. KERR_INVAL for a line that does not parse, KERR_NOSPC when
 * the table is full, KERR_BUSY for a size change of a mapped area. */
int namedarea_apply(const char *line, uint32_t n);

#endif
