/* pvr_ccb — see pvr_ccb.h. */
#include "drivers/pvr/pvr_ccb.h"

#include "core/errno.h"

static void in_order(void) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

void pvr_ccb_init(struct pvr_ccb *r, void *ctl, void *commands, uint32_t count, uint32_t command_bytes) {
    *r = (struct pvr_ccb){.ctl = ctl, .commands = commands, .count = count,
                          .words = command_bytes / (uint32_t)sizeof(uint32_t)};
    r->ctl->write_offset = 0;
    r->ctl->read_offset = 0;
    r->ctl->wrap_mask = count - 1u;
    r->ctl->cmd_size = command_bytes;
}

uint32_t pvr_ccb_next(const struct pvr_ccb *r) {
    return r->ctl->write_offset & (r->count - 1u);
}

static uint32_t oldest(const struct pvr_ccb *r) {
    return r->ctl->read_offset & (r->count - 1u);
}

uint32_t pvr_ccb_waiting(const struct pvr_ccb *r) {
    return (pvr_ccb_next(r) - oldest(r)) & (r->count - 1u);
}

bool pvr_ccb_full(const struct pvr_ccb *r) {
    return pvr_ccb_waiting(r) == r->count - 1u;
}

int pvr_ccb_put(struct pvr_ccb *r, const void *command) {
    const uint32_t *from = command, slot = pvr_ccb_next(r);
    if (pvr_ccb_full(r)) {
        return KERR_BUSY;
    }
    for (uint32_t i = 0; i < r->words; i++) {
        r->commands[slot * r->words + i] = from[i];
    }
    in_order();
    r->ctl->write_offset = (slot + 1u) & (r->count - 1u);
    in_order();
    return KERR_OK;
}

bool pvr_ccb_take(struct pvr_ccb *r, void *command) {
    uint32_t *to = command, slot = oldest(r);
    if (pvr_ccb_waiting(r) == 0) {
        return false;
    }
    in_order();
    for (uint32_t i = 0; i < r->words; i++) {
        to[i] = r->commands[slot * r->words + i];
    }
    in_order(); /* the slot is the firmware's again */
    r->ctl->read_offset = (slot + 1u) & (r->count - 1u);
    return true;
}
