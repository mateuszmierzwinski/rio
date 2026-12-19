/* unwind — see unwind.h. */
#include "core/unwind.h"

struct record {
    uint64_t ra;
    uint64_t fp;
};

/* The record below `fp`, if it may be one: aligned, above `low`, on the
 * stack that ends at `top`, and readable. */
static bool record_at(uint64_t fp, uint64_t low, uint64_t top, const struct unwind_ports *p,
                      struct record *r) {
    return (fp & 15u) == 0 && fp >= low + 16u && fp <= top && p->read(p->self, fp - 8u, &r->ra) &&
           p->read(p->self, fp - 16u, &r->fp);
}

uint32_t unwind_walk(struct unwind_at at, uint64_t low, const struct unwind_ports *p) {
    uint64_t top = low > UINT64_MAX - UNWIND_STACK ? UINT64_MAX : low + UNWIND_STACK;
    uint32_t n = 0;
    struct record r;
    if (at.pc != 0) {
        p->visit(p->self, at.pc, true);
        n++;
    }
    while (n < UNWIND_MOST && record_at(at.fp, low, top, p, &r) && r.ra != 0) {
        low = at.fp;
        p->visit(p->self, r.ra, false);
        n++;
        if (!p->is_trap_return(p->self, r.ra)) {
            at.fp = r.fp;
            continue;
        }
        /* The trap frame is where the handler's stack began. */
        if (n == UNWIND_MOST || !p->trap(p->self, at.fp, &at)) {
            break;
        }
        p->visit(p->self, at.pc, true);
        n++;
    }
    return n;
}
