/* statcache — `stat` of a path asked before, answered from memory without
 * the kernel lock (Matt's goal of 2027-01-01: file operations at Linux's
 * latency on this chip, or under it).
 *
 * A `stat` costs this kernel 28 us of its own work: the trap's way in and
 * out, the path resolved, the attributes read. Linux's whole call is 3 us.
 * So the answer to a `newfstatat` is kept, by the path as the program wrote
 * it (absolute, under 96 bytes), its follow flag and the caller's uid and
 * gid, and the next such call is answered on the short way of
 * kernel/fastcall.h: the path read from the program under the trap's guard,
 * the entry found, its 128 bytes stored. An entry stands only while nothing
 * has changed on any filesystem since before it was asked for
 * (kernel/fschange.h), and only answers that came from this kernel's XFS are
 * kept: nothing of /proc, /dev, /sys or another mounted filesystem.
 *
 * `minikern.nostatcache` is the control; `/proc/kcost` counts. */
#ifndef MINIKERN_KERNEL_STATCACHE_H
#define MINIKERN_KERNEL_STATCACHE_H

#include <stdbool.h>
#include <stdint.h>

#include "arch/riscv/trap.h"

#define STATCACHE_PATH 96u
#define STATCACHE_STAT 128u

struct statcache_asker {
    uint32_t uid, gid;
};

void statcache_enable(bool on);

/* An answer kept: `as_of` is `fschange_now()` from before it was asked for. */
void statcache_keep(uint64_t as_of, const char *path, uint32_t flags, struct statcache_asker who,
                    const uint8_t stat[STATCACHE_STAT]);

/* The call in `tf`, if it is a `newfstatat` this can answer: answered (the result in the frame) and true. */
bool statcache_answer(struct trapframe *tf, struct statcache_asker who);

void statcache_counts(uint64_t *answered, uint64_t *kept);

#endif
