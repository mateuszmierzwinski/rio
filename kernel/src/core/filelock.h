/* filelock.h — whole-file advisory locks: the table `flock` keeps.
 *
 * A lock here is an **open file description's**, as BSD and Linux have it,
 * and not a process's (those are core/reclock.h's): descriptors that share
 * a description (`dup`, a fork) share its lock, and the lock goes when the
 * description does, not at the first `close`. Many may hold a file shared,
 * or one exclusive. A holder that asks again changes its own lock.
 *
 * Mesa's shader cache takes one before it writes an entry and gives the
 * entry up when it cannot: without this call nothing it compiled was kept
 * (2027-01-01, found with Firefox's start).
 *
 * Pure: a fixed table, no allocation. */
#ifndef MINIKERN_CORE_FILELOCK_H
#define MINIKERN_CORE_FILELOCK_H

#include <stdint.h>

#define FILELOCK_MAX 128u

#define FILELOCK_SHARED 1u
#define FILELOCK_EXCLUSIVE 2u

/* Empties the table. */
void filelock_reset(void);

/* `owner` (a description) takes file `key` shared or exclusive, in place of
 * whatever it held on it. KERR_OK; KERR_AGAIN when another owner's lock is
 * in the way (the owner's own lock is then as it was); KERR_NOLCK when the
 * table is full; KERR_INVAL for another `type`. */
int filelock_take(uint64_t key, uint64_t owner, uint32_t type);

/* `owner` lets go of file `key`; nothing when it held none. */
void filelock_drop(uint64_t key, uint64_t owner);

/* Every lock of `owner` let go: its description is gone. */
void filelock_drop_owner(uint64_t owner);

/* Locks held in all. */
uint32_t filelock_count(void);

#endif
