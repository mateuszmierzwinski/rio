/* syncfile — a fence as a file descriptor, Linux's "sync file" (plan E2.9).
 *
 * The display gives one for a commit's OUT_FENCE_PTR, signalled when the
 * picture is on the screen; a commit's IN_FENCE_FD may name one. `poll`
 * says readable once the fence is signalled; SYNC_IOC_FILE_INFO tells its
 * status. Merging and the fences' list are not offered (ENOTTY). */
#ifndef MINIKERN_KERNEL_SYNCFILE_H
#define MINIKERN_KERNEL_SYNCFILE_H

#include <stdint.h>

#include "core/syncobj.h"

/* A new descriptor (O_CLOEXEC) holding `f`; the fd, or a KERR_. */
int syncfile_new(struct sync_fence *f);

/* The fence behind descriptor `fd`, held for the caller (sync_fence_put);
 * NULL and `*why` KERR_BADF or KERR_INVAL for a descriptor of another kind. */
struct sync_fence *syncfile_fence_of(int32_t fd, int32_t *why);

/* Fences have been signalled: everybody polling a sync file looks again. */
void syncfile_wake_all(void);

#endif
