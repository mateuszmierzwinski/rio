/* pvr_cmd — see pvr_cmd.h. */
#include "drivers/pvr/pvr_cmd.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/pvr/pvr_regs.h"
#include "pvr_rogue_cr_defs.h"

#define GENERAL_PURPOSE 0u /* the firmware's own worker, which reads the ring */

static volatile uint32_t *answers(const struct pvr_cmd *c) {
    return pvr_fw_cpu(c->fw, PVR_FW_KCCB_ANSWERS);
}

void pvr_cmd_open(struct pvr_cmd *c, struct pvr_fw *fw, const struct pvr_cmd_ports *ports) {
    c->fw = fw;
    c->ports = ports;
    c->restart_wanted = false;
    c->open = true;
}

void pvr_cmd_close(struct pvr_cmd *c) {
    c->open = false;
    c->epoch++;
    if (c->ports != NULL) {
        c->ports->wake(c);
    }
}

/* Until something happens; false once the deadline has passed. */
static bool wait_more(struct pvr_cmd *c, uint64_t deadline) {
    (void)c->ports->wait(c, deadline);
    return timer_ns() < deadline;
}

bool pvr_cmd_has_room(const struct pvr_cmd *c) {
    return c->open && !pvr_ccb_full(&c->fw->to);
}

void pvr_cmd_give(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd, uint32_t *slot) {
    *slot = pvr_ccb_next(&c->fw->to);
    answers(c)[*slot] = ROGUE_FWIF_KCCB_RTN_SLOT_NO_RESPONSE;
    (void)pvr_ccb_put(&c->fw->to, cmd); /* there is room */
    pvr_write32(ROGUE_CR_MTS_SCHEDULE, GENERAL_PURPOSE);
    c->sent++;
}

int pvr_cmd_send(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd, uint32_t *slot) {
    uint64_t deadline = timer_ns() + PVR_CMD_LIMIT_NS;
    bool time_left = true;
    while (c->open && pvr_ccb_full(&c->fw->to)) {
        if (!time_left) {
            return KERR_BUSY;
        }
        time_left = wait_more(c, deadline);
    }
    if (!c->open) {
        return KERR_IO;
    }
    pvr_cmd_give(c, cmd, slot);
    return KERR_OK;
}

static bool is_done(const struct pvr_cmd *c, uint32_t slot) {
    return (answers(c)[slot] & ROGUE_FWIF_KCCB_RTN_SLOT_CMD_EXECUTED) != 0;
}

/* An answer may come without its interrupt; then it is found at the deadline,
 * and counted, as it costs a second. */
static int wait_for(struct pvr_cmd *c, uint32_t slot) {
    uint64_t deadline = timer_ns() + PVR_CMD_LIMIT_NS;
    uint32_t epoch = c->epoch;
    bool time_left = true;
    while (c->epoch == epoch && !is_done(c, slot) && time_left) {
        time_left = wait_more(c, deadline);
    }
    if (c->epoch != epoch) {
        return KERR_IO;
    }
    if (!is_done(c, slot)) {
        return KERR_TIMEDOUT;
    }
    c->missed += time_left ? 0u : 1u;
    return KERR_OK;
}

int pvr_cmd_run(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd, uint32_t *answer) {
    uint32_t slot = 0;
    int rc;
    if (!c->open) {
        return KERR_IO;
    }
    c->ports->hold(1);
    rc = pvr_cmd_send(c, cmd, &slot);
    rc = rc != KERR_OK ? rc : wait_for(c, slot);
    if (rc == KERR_OK && answer != NULL) {
        *answer = answers(c)[slot];
    }
    c->ports->hold(-1);
    return rc;
}

/* The firmware found the hardware hung, and went on without that job. */
static void say_reset(const struct rogue_fwif_fwccb_cmd_context_reset_data *d) {
    kprintf("pvr: context %u%s was reset, reason %u, data master %u, job %u\n", d->server_common_context_id,
            (d->flags & ROGUE_FWIF_FWCCB_CMD_CONTEXT_RESET_FLAG_ALL_CTXS) != 0 ? " and all others" : "",
            d->reset_reason, d->dm, d->reset_job_ref);
    if ((d->flags & ROGUE_FWIF_FWCCB_CMD_CONTEXT_RESET_FLAG_PF) != 0) {
        kprintf("pvr: it used GPU address 0x%llx, where nothing is mapped\n", (unsigned long long)d->fault_address);
    }
}

static void take_command(struct pvr_cmd *c, const struct rogue_fwif_fwccb_cmd *cmd) {
    c->from_firmware++;
    switch (cmd->cmd_type) {
    case ROGUE_FWIF_FWCCB_CMD_REQUEST_GPU_RESTART:
        kprintf("pvr: the firmware asks for a restart\n");
        c->restart_wanted = true;
        break;
    case ROGUE_FWIF_FWCCB_CMD_FREELIST_GROW:
    case ROGUE_FWIF_FWCCB_CMD_FREELISTS_RECONSTRUCTION:
        c->ports->asked(cmd);
        break;
    case ROGUE_FWIF_FWCCB_CMD_CONTEXT_RESET_NOTIFICATION:
        say_reset(&cmd->cmd_data.cmd_context_reset_notification);
        break;
    case ROGUE_FWIF_FWCCB_CMD_UPDATE_STATS:
        break; /* nobody reads them */
    default:
        kprintf("pvr: the firmware sent command %08x, which nobody here knows\n", (uint32_t)cmd->cmd_type);
    }
}

void pvr_cmd_interrupt(struct pvr_cmd *c) {
    struct rogue_fwif_fwccb_cmd cmd;
    if (!c->open) {
        return;
    }
    c->interrupts++;
    while (pvr_ccb_take(&c->fw->from, &cmd)) {
        take_command(c, &cmd);
    }
    c->ports->wake(c);
}

int pvr_cmd_forget_tables(struct pvr_cmd *c) {
    struct rogue_fwif_kccb_cmd cmd = {.cmd_type = ROGUE_FWIF_KCCB_CMD_MMUCACHE};
    if (!c->open) {
        return KERR_IO;
    }
    cmd.cmd_data.mmu_cache_data.cache_flags =
        ROGUE_FWIF_MMUCACHEDATA_FLAGS_PT | ROGUE_FWIF_MMUCACHEDATA_FLAGS_PD | ROGUE_FWIF_MMUCACHEDATA_FLAGS_PC |
        ROGUE_FWIF_MMUCACHEDATA_FLAGS_TLB | ROGUE_FWIF_MMUCACHEDATA_FLAGS_INTERRUPT;
    cmd.cmd_data.mmu_cache_data.mmu_cache_sync_fw_addr = c->fw->part[PVR_FW_MMUCACHE_SYNC].address;
    return pvr_cmd_run(c, &cmd, NULL);
}

int pvr_cmd_log(struct pvr_cmd *c, uint32_t groups) {
    const struct rogue_fwif_kccb_cmd cmd = {.cmd_type = ROGUE_FWIF_KCCB_CMD_LOGTYPE_UPDATE};
    volatile struct rogue_fwif_tracebuf *t;
    if ((groups & ~ROGUE_FWIF_LOG_TYPE_GROUP_MASK) != 0) {
        return KERR_INVAL;
    }
    c->fw->log_groups = groups;
    t = pvr_fw_cpu(c->fw, PVR_FW_TRACE_CTL);
    t->log_type = groups == 0 ? ROGUE_FWIF_LOG_TYPE_NONE : groups | ROGUE_FWIF_LOG_TYPE_TRACE;
    return pvr_cmd_run(c, &cmd, NULL);
}

/* A power command is done when the firmware says so in a word of its own,
 * without an interrupt. */
static int power_command(struct pvr_cmd *c, const struct rogue_fwif_kccb_cmd *cmd) {
    volatile uint32_t *done = pvr_fw_cpu(c->fw, PVR_FW_POWER_SYNC);
    uint64_t deadline = timer_ns() + PVR_CMD_LIMIT_NS;
    uint32_t slot;
    int rc;
    *done = 0;
    rc = pvr_cmd_send(c, cmd, &slot);
    while (rc == KERR_OK && *done == 0) {
        if (timer_ns() >= deadline) {
            return KERR_TIMEDOUT;
        }
        c->fw->machine.sleep_until(timer_ns() + 100000u);
    }
    return rc;
}

int pvr_cmd_quiesce(struct pvr_cmd *c) {
    struct rogue_fwif_kccb_cmd cmd = {.cmd_type = ROGUE_FWIF_KCCB_CMD_POW};
    int rc;
    cmd.cmd_data.pow_data.pow_type = ROGUE_FWIF_POW_FORCED_IDLE_REQ;
    cmd.cmd_data.pow_data.power_req_data.pow_request_type = ROGUE_FWIF_POWER_FORCE_IDLE;
    rc = power_command(c, &cmd);
    if (rc != KERR_OK) {
        return rc;
    }
    cmd.cmd_data.pow_data.pow_type = ROGUE_FWIF_POW_OFF_REQ;
    cmd.cmd_data.pow_data.power_req_data.forced = true;
    return power_command(c, &cmd);
}
