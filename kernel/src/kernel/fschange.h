/* fschange — one count of everything that can change what a filesystem
 * answers (the file-operations work, 2027-01-01).
 *
 * Whoever keeps an answer to give again without asking (kernel/statcache.h)
 * notes the count before it asks, and the answer stands only while the count
 * is the same. Whoever changes anything a path, an inode or a mount table
 * says calls `fschange_note` first: an exclusive hold of a volume, a write
 * or a truncation through the page cache, a mount, an unmount. Crude on
 * purpose: one change forgets every kept answer, and none can be stale. */
#ifndef MINIKERN_KERNEL_FSCHANGE_H
#define MINIKERN_KERNEL_FSCHANGE_H

#include <stdint.h>

extern uint64_t fschange_count;

static inline void fschange_note(void) {
    (void)__atomic_add_fetch(&fschange_count, 1u, __ATOMIC_ACQ_REL);
}

static inline uint64_t fschange_now(void) {
    return __atomic_load_n(&fschange_count, __ATOMIC_ACQUIRE);
}

#endif
