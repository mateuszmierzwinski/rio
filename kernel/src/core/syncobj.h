/* syncobj — fences and the objects that hold them (plan C6.3).
 *
 * A **fence** is a promise that something will be finished; a GPU job gives
 * one out and signals it once. A **sync object** is a program's slot for a
 * fence: binary (it holds one) or a timeline, where each point has a fence and
 * is reached when that one and every earlier point's are signalled. The rules
 * are those of Linux's DRM sync objects, as Mesa uses them.
 *
 * **Fences never nest deeper than three**: a chain of points, each of which
 * holds a leaf or a flat list of leaves. A program can move a timeline into
 * itself for ever; nested, that would be a recursion as deep as it likes.
 *
 * Pure; memory and the wake-up are ports. Callers hold the kernel lock. */
#ifndef MINIKERN_CORE_SYNCOBJ_H
#define MINIKERN_CORE_SYNCOBJ_H

#include <stdbool.h>
#include <stdint.h>

#define SYNC_LEAVES_MAX 256u  /* unfinished fences one point may wait for */
#define SYNC_POINTS_MAX 1024u /* unfinished points a timeline may hold */

struct sync_fence;

struct syncobj {
    uint32_t refs;
    struct sync_fence *fence; /* NULL: nothing was submitted yet */
};

struct sync_ports {
    void *(*alloc)(uint32_t bytes); /* zeroed, or NULL */
    void (*release)(void *p);
    void (*changed)(void); /* a fence was signalled or a sync object got one */
};

void sync_init(const struct sync_ports *ports);

/* A new leaf, the caller's one reference; NULL without memory. */
struct sync_fence *sync_fence_create(bool signalled);

/* Who will signal a leaf: said by that one, and forgotten once it has. So a
 * fence that has an owner has one that is still there. */
void sync_fence_set_owner(struct sync_fence *leaf, void *owner);
void *sync_fence_owner(const struct sync_fence *leaf);

/* The leaves that f still waits for, a reference of the caller's to each, in
 * `of`, which has room for SYNC_LEAVES_MAX. Returns how many, or KERR_NOSPC for
 * more than that, and then none. */
int sync_fence_leaves(struct sync_fence *f, struct sync_fence **of);
struct sync_fence *sync_fence_get(struct sync_fence *f);
void sync_fence_put(struct sync_fence *f); /* NULL is nothing */
void sync_fence_signal(struct sync_fence *f);
bool sync_fence_signalled(struct sync_fence *f);

struct syncobj *syncobj_create(void);
struct syncobj *syncobj_get(struct syncobj *s);
void syncobj_put(struct syncobj *s);

/* Makes f (or NULL: nothing) all that s holds. */
void syncobj_replace(struct syncobj *s, struct sync_fence *f);

/* Adds f to s as timeline point `point`; one not past the last is moved up to
 * it. KERR_NOMEM without memory or past the limits above, s unchanged. */
int syncobj_add_point(struct syncobj *s, struct sync_fence *f, uint64_t point);

/* The fence of `point` (0: of all s holds), a reference of the caller's, or
 * NULL in *out when it was reached long ago. KERR_INVAL when nothing was
 * submitted for it yet. */
int syncobj_find(const struct syncobj *s, uint64_t point, struct sync_fence **out);

/* The last point reached, or the last submitted; 0 for a binary one. */
uint64_t syncobj_reached(const struct syncobj *s);
uint64_t syncobj_submitted(const struct syncobj *s);

/* ── waiting ────────────────────────────────────────────────────────────── */

#define SYNC_WAIT_ALL 1u
#define SYNC_WAIT_FOR_SUBMIT 2u /* wait for a fence to be there at all, too */
#define SYNC_WAIT_AVAILABLE 4u  /* only for that */

struct sync_wait_one {
    struct syncobj *obj; /* a reference of the wait's */
    uint64_t point;
    struct sync_fence *fence;
    bool found; /* fence is it; NULL: reached long ago */
};

struct sync_wait {
    struct sync_wait_one *of;
    uint32_t count;
    uint32_t flags;
    uint32_t first; /* what `first_signaled` reports: UINT32_MAX until one is known */
    bool looked;
};

/* Looks once: 1 when the wait is over, 0 when not yet, KERR_INVAL at the
 * first look when a fence is missing and the wait is not for submission. */
int sync_wait_look(struct sync_wait *w);

/* Gives back every reference the wait holds. */
void sync_wait_end(struct sync_wait *w);

#endif
