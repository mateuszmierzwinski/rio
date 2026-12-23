#include "core/bootprogress.h"

void bootprogress_reach(struct bootprogress *p, uint32_t permille) {
    permille = permille > BOOTPROGRESS_DONE ? BOOTPROGRESS_DONE : permille;
    if (permille > p->target) {
        p->target = permille;
    }
}

void bootprogress_program_started(struct bootprogress *p) {
    if (p->target < BOOTPROGRESS_PROGRAMS_END) {
        uint32_t left = BOOTPROGRESS_PROGRAMS_END - p->target;
        p->target += left / 8u != 0u ? left / 8u : 1u;
    }
}

uint32_t bootprogress_step(struct bootprogress *p) {
    if (p->shown > p->target) {
        p->shown = p->target; /* a record somebody filled wrongly: never past the target */
    } else if (p->shown < p->target) {
        uint32_t gap = p->target - p->shown;
        p->shown += gap / 3u != 0u ? gap / 3u : 1u;
    }
    return p->shown;
}
