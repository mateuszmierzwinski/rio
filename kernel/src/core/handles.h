/* handles — integer handles for pointers, safe against reuse (plan C0.5).
 *
 * A handle is `generation << slot_bits | slot`. Freeing a slot moves its
 * generation on, so a stale handle finds nothing, never the slot's next
 * tenant: the property a GPU driver's per-file buffer and context handles
 * need (a program must not reach another's object by reusing a number), and
 * the one the kernel's named-object registry was built on (core/kobject.c
 * now uses this). Handle 0 is never issued.
 *
 * **No allocation.** The caller gives the storage: an object array and a
 * generation array of 1 << slot_bits entries each (static for the kernel's
 * registry, allocated per open file by a driver). A full table refuses with
 * 0 and counts it.
 *
 * Not locked: callers hold the kernel lock, as for every core table. Pure,
 * host-tested (handles_test).
 */
#ifndef MINIKERN_CORE_HANDLES_H
#define MINIKERN_CORE_HANDLES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HANDLES_MAX_SLOT_BITS 20u

struct handles {
    void **objs;
    uint32_t *gens;
    uint32_t slot_bits;
    uint32_t hint;
    uint32_t used;
    uint64_t refused; /* adds a full table turned away */
};

/* Sets h up over objs and gens (each 1 << slot_bits long, 1..20 bits) and
 * empties it. False, and h untouched, for a bad size or NULL storage. */
bool handles_init(struct handles *h, void **objs, uint32_t *gens, uint32_t slot_bits);

/* The new handle of obj, or 0 when obj is NULL or the table is full. */
uint32_t handles_add(struct handles *h, void *obj);

/* The object of handle, or NULL for 0, a stale or an out-of-range handle. */
void *handles_find(const struct handles *h, uint32_t handle);

/* Frees handle's slot and returns its object, or NULL (nothing freed) when
 * the handle does not name a live slot. */
void *handles_remove(struct handles *h, uint32_t handle);

/* Calls fn for every live (handle, object) in slot order until it returns
 * false; returns how many it called. */
size_t handles_each(const struct handles *h, bool (*fn)(uint32_t handle, void *obj, void *ctx),
                    void *ctx);

#endif
