/* kref — a reference count with its failure modes made visible (plan C0.5).
 *
 * `kref_init` starts at 1 (the creator's reference). `kref_get` refuses at
 * the ceiling instead of wrapping: a count that wraps to 0 frees an object
 * that is still in use, which is a use-after-free a program could aim for.
 * `kref_put` calls release exactly once, at the drop to 0; a put on a count
 * already at 0 is a double release, so it is **counted** (kref_misuse) and
 * frees nothing a second time.
 *
 * Not atomic: callers hold the kernel lock, as for every core structure.
 * Pure, host-tested (kref_test).
 */
#ifndef MINIKERN_CORE_KREF_H
#define MINIKERN_CORE_KREF_H

#include <stdbool.h>
#include <stdint.h>

#define KREF_MAX 0x7fffffffu

struct kref {
    uint32_t count;
};

void kref_init(struct kref *r);

/* Takes a reference; false (nothing taken, counted as misuse) at the
 * ceiling, or at 0: a released object must not be revived. */
bool kref_get(struct kref *r);

/* Drops a reference; calls release(r) when it was the last and returns
 * true. A put at 0 is counted in kref_misuse() and returns false. */
bool kref_put(struct kref *r, void (*release)(struct kref *r));

uint32_t kref_read(const struct kref *r);

/* Gets refused at the ceiling plus puts at zero, since boot. */
uint64_t kref_misuse(void);

#endif
