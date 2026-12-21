/* futexop — see futexop.h (plan B2.2). */
#include "core/futexop.h"

#include "core/errno.h"

/* takes_clock: the commands FUTEX_CLOCK_REALTIME may be combined with. */
static bool takes_clock(uint32_t cmd) {
    return cmd == FUTEX_CMD_WAIT || cmd == FUTEX_CMD_WAIT_BITSET;
}

static int decode_command(uint32_t op, uint32_t bits, struct futex_request *r) {
    uint32_t cmd = op & ~(FUTEX_FLAG_PRIVATE | FUTEX_FLAG_REALTIME);
    bool realtime = (op & FUTEX_FLAG_REALTIME) != 0;
    if (realtime && !takes_clock(cmd)) {
        return KERR_NOSYS;
    }
    *r = (struct futex_request){.realtime = realtime, .bits = FUTEX_BITSET_ANY};
    switch (cmd) {
    case FUTEX_CMD_WAIT:
        r->kind = FUTEX_DO_WAIT;
        return KERR_OK;
    case FUTEX_CMD_WAKE:
        r->kind = FUTEX_DO_WAKE;
        return KERR_OK;
    case FUTEX_CMD_REQUEUE:
    case FUTEX_CMD_CMP_REQUEUE:
        r->kind = FUTEX_DO_REQUEUE;
        r->compare = cmd == FUTEX_CMD_CMP_REQUEUE;
        return KERR_OK;
    case FUTEX_CMD_WAIT_BITSET:
        *r = (struct futex_request){FUTEX_DO_WAIT, true, realtime, false, bits, false};
        return bits != 0 ? KERR_OK : KERR_INVAL;
    case FUTEX_CMD_WAKE_BITSET:
        *r = (struct futex_request){FUTEX_DO_WAKE, false, false, false, bits, false};
        return bits != 0 ? KERR_OK : KERR_INVAL;
    default:
        return KERR_NOSYS;
    }
}

bool futex_counts_valid(uint32_t wake, uint32_t move) {
    return (int32_t)wake >= 0 && (int32_t)move >= 0;
}

bool futex_address_valid(uint64_t addr) {
    return addr != 0 && (addr & 3u) == 0;
}

int futex_decode(uint32_t op, uint32_t bits, struct futex_request *r) {
    int rc = decode_command(op, bits, r);
    r->shared = (op & FUTEX_FLAG_PRIVATE) == 0;
    return rc;
}
