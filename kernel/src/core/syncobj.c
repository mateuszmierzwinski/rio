/* syncobj — see syncobj.h. */
#include "core/syncobj.h"

#include <stddef.h>

#include "core/errno.h"

enum fence_kind {
    FENCE_LEAF,  /* signalled by its owner */
    FENCE_ALL,   /* when every one of `of`, all leaves, is */
    FENCE_POINT, /* a timeline's: when of[0], a leaf or an ALL, and `before` are */
};

struct sync_fence {
    uint32_t refs;
    enum fence_kind kind;
    bool signalled;            /* it, or for a point its own part: once true, for ever */
    void *owner;               /* a leaf: who signals it, until then */
    uint64_t collected;        /* a leaf: the flattening that last took it */
    uint32_t depth;            /* FENCE_POINT: points from here down */
    uint64_t seqno;            /* FENCE_POINT */
    uint64_t seqno_before;     /* the last point's before this one, even when that is dropped */
    struct sync_fence *before; /* the earlier point, or what the object held; NULL when reached */
    uint32_t count;
    struct sync_fence *of[];
};

static struct sync_ports port;

void sync_init(const struct sync_ports *ports) {
    port = *ports;
}

/* ── fences ─────────────────────────────────────────────────────────────── */

static struct sync_fence *new_fence(enum fence_kind kind, uint32_t count) {
    struct sync_fence *f = port.alloc((uint32_t)(sizeof *f + count * sizeof f->of[0]));
    if (f != NULL) {
        f->refs = 1;
        f->kind = kind;
        f->count = count;
    }
    return f;
}

struct sync_fence *sync_fence_create(bool signalled) {
    struct sync_fence *f = new_fence(FENCE_LEAF, 0);
    if (f != NULL) {
        f->signalled = signalled;
    }
    return f;
}

struct sync_fence *sync_fence_get(struct sync_fence *f) {
    if (f != NULL) {
        f->refs++;
    }
    return f;
}

/* A loop along a timeline, which may be long, and a recursion into `of`,
 * which is at most two deep. */
void sync_fence_put(struct sync_fence *f) {
    while (f != NULL && --f->refs == 0) {
        struct sync_fence *before = f->before;
        for (uint32_t i = 0; i < f->count; i++) {
            sync_fence_put(f->of[i]);
        }
        port.release(f);
        f = before;
    }
}

void sync_fence_set_owner(struct sync_fence *leaf, void *owner) {
    leaf->owner = owner;
}

void *sync_fence_owner(const struct sync_fence *leaf) {
    return leaf->owner;
}

void sync_fence_signal(struct sync_fence *f) {
    if (!f->signalled) {
        f->signalled = true;
        f->owner = NULL;
        port.changed();
    }
}

/* A leaf or an ALL; a point without what came before it. **A yes is
 * remembered**: a wait may look at a thousand objects of a thousand points of
 * hundreds of fences, with the kernel lock held, again and again. */
static bool own_part_signalled(struct sync_fence *f) {
    if (f->signalled || f->kind == FENCE_LEAF) {
        return f->signalled;
    }
    for (uint32_t i = 0; i < f->count; i++) {
        if (!own_part_signalled(f->of[i])) {
            return false;
        }
    }
    f->signalled = true;
    return true;
}

bool sync_fence_signalled(struct sync_fence *f) {
    for (; f != NULL; f = f->before) {
        if (!own_part_signalled(f)) {
            return false;
        }
    }
    return true;
}

/* ── flattening ─────────────────────────────────────────────────────────── */

struct leaves {
    struct sync_fence *of[SYNC_LEAVES_MAX];
    uint32_t count;
    uint64_t pass; /* this flattening's number, which marks what it took */
};

/* Adds a pending leaf that is not there yet; false when there are too many. */
static bool add_leaf(struct leaves *l, struct sync_fence *leaf) {
    if (leaf->signalled || leaf->collected == l->pass) {
        return true;
    }
    if (l->count == SYNC_LEAVES_MAX) {
        return false;
    }
    leaf->collected = l->pass;
    l->of[l->count++] = leaf;
    return true;
}

static bool add_leaves_of(struct leaves *l, struct sync_fence *f) {
    if (f->kind == FENCE_LEAF) {
        return add_leaf(l, f);
    }
    for (uint32_t i = 0; i < f->count; i++) {
        if (!add_leaves_of(l, f->of[i])) {
            return false;
        }
    }
    return true;
}

/* What f still waits for, into one list that all calls share: 2 KiB are too
 * much for a kernel stack, and the lock is held. NULL when they are too many. */
static const struct leaves *pending_leaves(struct sync_fence *f) {
    static struct leaves l;
    l.count = 0;
    l.pass++;
    for (struct sync_fence *at = f; at != NULL; at = at->before) {
        if (!add_leaves_of(&l, at)) {
            return NULL;
        }
    }
    return &l;
}

int sync_fence_leaves(struct sync_fence *f, struct sync_fence **of) {
    const struct leaves *l = pending_leaves(f);
    for (uint32_t i = 0; l != NULL && i < l->count; i++) {
        of[i] = sync_fence_get(l->of[i]);
    }
    return l == NULL ? KERR_NOSPC : (int)l->count;
}

/* The same as one leaf or one flat list: a reference of the caller's, or
 * NULL. */
static struct sync_fence *flattened(struct sync_fence *f) {
    const struct leaves *l = pending_leaves(f);
    struct sync_fence *all;
    if (l == NULL) {
        return NULL;
    }
    if (l->count < 2u) {
        return l->count == 0 ? sync_fence_create(true) : sync_fence_get(l->of[0]);
    }
    all = new_fence(FENCE_ALL, l->count);
    for (uint32_t i = 0; all != NULL && i < l->count; i++) {
        all->of[i] = sync_fence_get(l->of[i]);
    }
    return all;
}

/* ── sync objects ───────────────────────────────────────────────────────── */

struct syncobj *syncobj_create(void) {
    struct syncobj *s = port.alloc((uint32_t)sizeof *s);
    if (s != NULL) {
        s->refs = 1;
    }
    return s;
}

struct syncobj *syncobj_get(struct syncobj *s) {
    s->refs++;
    return s;
}

void syncobj_put(struct syncobj *s) {
    if (s != NULL && --s->refs == 0) {
        sync_fence_put(s->fence);
        port.release(s);
    }
}

void syncobj_replace(struct syncobj *s, struct sync_fence *f) {
    struct sync_fence *old = s->fence;
    s->fence = sync_fence_get(f);
    sync_fence_put(old);
    port.changed();
}

static bool is_point(const struct sync_fence *f) {
    return f != NULL && f->kind == FENCE_POINT;
}

int syncobj_add_point(struct syncobj *s, struct sync_fence *f, uint64_t point) {
    struct sync_fence *last = s->fence, *before = sync_fence_signalled(last) ? NULL : last;
    uint32_t depth = before == NULL ? 1u : (is_point(before) ? before->depth : 1u) + 1u;
    struct sync_fence *part = depth > SYNC_POINTS_MAX ? NULL : flattened(f);
    struct sync_fence *p = part == NULL ? NULL : new_fence(FENCE_POINT, 1);
    if (p == NULL) {
        sync_fence_put(part);
        return KERR_NOMEM;
    }
    p->of[0] = part;
    p->depth = depth;
    p->seqno_before = syncobj_submitted(s);
    p->seqno = point > p->seqno_before ? point : p->seqno_before;
    p->before = sync_fence_get(before);
    s->fence = p;
    sync_fence_put(last);
    port.changed();
    return KERR_OK;
}

int syncobj_find(const struct syncobj *s, uint64_t point, struct sync_fence **out) {
    struct sync_fence *f = s->fence;
    *out = NULL;
    if (f == NULL || (point != 0 && (!is_point(f) || f->seqno < point))) {
        return KERR_INVAL;
    }
    while (point != 0 && f != NULL && f->seqno_before >= point) {
        f = f->before; /* NULL: reached, and dropped since */
    }
    *out = sync_fence_get(f);
    return KERR_OK;
}

uint64_t syncobj_submitted(const struct syncobj *s) {
    return is_point(s->fence) ? s->fence->seqno : 0u;
}

uint64_t syncobj_reached(const struct syncobj *s) {
    uint64_t reached = syncobj_submitted(s);
    for (struct sync_fence *f = s->fence; f != NULL; f = f->before) {
        if (!own_part_signalled(f)) {
            reached = f->seqno_before; /* 0 for what was there before the first point */
        }
    }
    return reached;
}

/* ── waiting ────────────────────────────────────────────────────────────── */

/* Whether this one is done, its fence looked up if it was not there yet. */
static int look_at_one(const struct sync_wait *w, struct sync_wait_one *one) {
    if (!one->found) {
        int rc = syncobj_find(one->obj, one->point, &one->fence);
        bool may_wait = (w->flags & (SYNC_WAIT_FOR_SUBMIT | SYNC_WAIT_AVAILABLE)) != 0;
        if (rc != KERR_OK) {
            return may_wait ? 0 : rc;
        }
        one->found = true;
    }
    return (w->flags & SYNC_WAIT_AVAILABLE) != 0 || sync_fence_signalled(one->fence) ? 1 : 0;
}

/* `first` follows Linux: the first one done at the first look, whatever is
 * waited for; later only a wait for any sets it. */
int sync_wait_look(struct sync_wait *w) {
    bool all = (w->flags & SYNC_WAIT_ALL) != 0;
    uint32_t done = 0, first = UINT32_MAX;
    for (uint32_t i = 0; i < w->count; i++) {
        int rc = look_at_one(w, &w->of[i]);
        if (rc < 0) {
            return rc;
        }
        first = rc == 1 && done == 0 ? i : first;
        done += (uint32_t)rc;
    }
    if (done > 0 && (!w->looked || !all)) {
        w->first = first;
    }
    w->looked = true;
    return done == w->count || (done > 0 && !all) ? 1 : 0;
}

void sync_wait_end(struct sync_wait *w) {
    for (uint32_t i = 0; i < w->count; i++) {
        sync_fence_put(w->of[i].fence);
        syncobj_put(w->of[i].obj);
    }
}
