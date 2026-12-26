#include "kernel/vpu_cmd.h"

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/vpu_jh7110.h"
#include "kernel/sched.h"

#define BUSY_LIMIT_NS 10000000000ull

uint32_t vpu_rd(uint32_t offset) {
    return vpu_jh7110_read(offset);
}

void vpu_wr(uint32_t offset, uint32_t value) {
    vpu_jh7110_write(offset, value);
}

int vpu_wait(uint32_t offset, uint32_t mask, uint32_t want, uint64_t limit_ns) {
    uint64_t until = timer_ns() + limit_ns;
    while ((vpu_rd(offset) & mask) != want) {
        if (timer_ns() > until) {
            return KERR_TIMEDOUT;
        }
        (void)sched_sleep_until(timer_ns() + 1000000ull);
    }
    return KERR_OK;
}

int vpu_wait_idle(void) {
    return vpu_wait(R_BUSY, UINT32_MAX, 0, BUSY_LIMIT_NS);
}

int vpu_command(uint32_t instance, uint32_t command) {
    if (instance != VPU_NO_INSTANCE) {
        vpu_wr(R_INSTANCE_INFO, instance);
    }
    vpu_wr(R_BUSY, 1);
    vpu_wr(R_COMMAND, command);
    vpu_wr(R_HOST_INT_REQ, 1);
    return vpu_wait_idle();
}

int vpu_query(uint32_t instance, uint32_t what) {
    vpu_wr(R_QUERY_OPTION, what);
    return vpu_command(instance, COMMAND_QUERY);
}

int vpu_cmd_taken(uint32_t *fail) {
    if (vpu_rd(R_RET_SUCCESS) != 0) {
        return KERR_OK;
    }
    *fail = vpu_rd(R_RET_FAIL_REASON);
    kprintf("vpu: the unit refused a command, reason 0x%x\n", *fail);
    return KERR_IO;
}

int vpu_wait_reason(uint32_t reasons, uint64_t limit_ns, uint32_t *raised) {
    uint64_t until = timer_ns() + limit_ns;
    *raised = 0;
    while ((*raised & reasons) == 0) {
        if (vpu_rd(R_INT_STATUS) != 0) {
            uint32_t reason = vpu_rd(R_VINT_REASON);
            vpu_wr(R_VINT_REASON_CLR, reason);
            vpu_wr(R_VINT_CLEAR, 1);
            *raised |= reason;
        } else if (timer_ns() > until) {
            return KERR_TIMEDOUT;
        } else {
            (void)sched_sleep_until(timer_ns() + 500000ull);
        }
    }
    return KERR_OK;
}
