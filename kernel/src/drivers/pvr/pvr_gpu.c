/* pvr_gpu — see pvr_gpu.h. */
#include "drivers/pvr/pvr_gpu.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/klog.h"
#include "core/errno.h"
#include "drivers/pvr/pvr_fwtrace.h"
#include "drivers/pvr/pvr_power.h"
#include "drivers/pvr/pvr_regs.h"
#include "drivers/pvr/pvr_start.h"
#include "lib/kfmt.h"
#include "pvr_rogue_cr_defs.h"

/* The SoC's memory map: the tree that the board's firmware passes has no node
 * for the GPU (docs/gpu/jh7110-gpu-hw.md). */
#define GPU_BASE 0x18000000ull
#define GPU_BYTES 0x100000ull

/* This driver is written for one core, and tells no other what to do. */
#define THE_CORE PVR_BVNC(36, 50, 54, 182)

#define STALLS_MAX 2u /* looks without a step, with commands waiting: Linux's */

static struct pvr_gpu gpu;
static struct pvr_ports around;
static struct fdt tree; /* its blob stays */

struct pvr_gpu *pvr_gpu(void) {
    return &gpu;
}

/* ── its identity and its firmware ──────────────────────────────────────── */

static int who_is_it(void) {
    gpu.bvnc = pvr_read64(ROGUE_CR_CORE_ID__PBVNC);
    if (gpu.bvnc == THE_CORE && !pvr_power_first()) {
        return KERR_OK;
    }
    if (gpu.bvnc != THE_CORE) {
        kprintf("pvr: core %u.%u.%u.%u, which this driver does not know\n", PVR_BVNC_PART(gpu.bvnc, 0),
                PVR_BVNC_PART(gpu.bvnc, 1), PVR_BVNC_PART(gpu.bvnc, 2), PVR_BVNC_PART(gpu.bvnc, 3));
        return KERR_NODEV;
    }
    klog_kept("pvr: core %u.%u.%u.%u\n", PVR_BVNC_PART(gpu.bvnc, 0), PVR_BVNC_PART(gpu.bvnc, 1),
              PVR_BVNC_PART(gpu.bvnc, 2), PVR_BVNC_PART(gpu.bvnc, 3));
    return KERR_OK;
}

static void drop_the_firmware(void) {
    around.drop((uint8_t *)(uintptr_t)gpu.firmware.data);
    gpu.firmware = (struct pvr_fwimage){0};
}

/* By the name Linux gives it. */
static int load_the_firmware(void) {
    char name[64];
    const char *why = "there is no such file";
    uint8_t *data = NULL;
    uint32_t size = 0;
    int rc;
    (void)kfmt_snprintf(name, sizeof name, "powervr/rogue_%u.%u.%u.%u_v1.fw", PVR_BVNC_PART(gpu.bvnc, 0),
                        PVR_BVNC_PART(gpu.bvnc, 1), PVR_BVNC_PART(gpu.bvnc, 2), PVR_BVNC_PART(gpu.bvnc, 3));
    rc = around.firmware(name, &data, &size);
    if (rc == KERR_OK) {
        rc = pvr_fwimage_open(&gpu.firmware, data, size, gpu.bvnc, &gpu.core, &why);
    }
    if (rc != KERR_OK) {
        kprintf("pvr: firmware %s: %s (rc %d)\n", name, why, rc);
        gpu.firmware.data = data;
        drop_the_firmware();
        return rc;
    }
    if (!pvr_power_first()) {
        return KERR_OK;
    }
    klog_kept("pvr: firmware %s: version %u.%u build %u, %u bytes\n", name,
            gpu.firmware.header->fw_version_major, gpu.firmware.header->fw_version_minor,
            gpu.firmware.header->fw_version_build, size);
    return KERR_OK;
}

/* Between a start's steps, whoever waits for the kernel lock has it once:
 * `alone` keeps every user of the GPU out meanwhile. */
static void between_steps(void) {
    if (around.let_others_in != NULL) {
        around.let_others_in();
    }
}

static int make_the_firmware(void) {
    const struct pvr_fw_machine m = {.image = &gpu.firmware,
                                     .core = &gpu.core,
                                     .registers = GPU_BASE,
                                     .core_hz = (uint32_t)pvr_core_hz(),
                                     .sleep_until = around.sleep_until};
    int rc = load_the_firmware();
    if (rc != KERR_OK) {
        return rc;
    }
    between_steps();
    rc = pvr_fw_make(&gpu.fw, &m);
    if (rc != KERR_OK) {
        drop_the_firmware();
    }
    return rc;
}

/* ── running and not ────────────────────────────────────────────────────── */

/* The processor stopped, and the clocks off: nothing of the GPU writes to
 * memory after it. */
static void halt(void) {
    int rc;
    around.irq(false);
    pvr_cmd_close(&gpu.cmd);
    rc = pvr_halt();
    if (rc != KERR_OK) {
        kprintf("pvr: something in the GPU was still at work (rc %d)\n", rc);
    }
    pvr_power_off();
}

/* With power and clocks on. */
static int run(void) {
    int rc = pvr_fw_run(&gpu.fw);
    if (rc != KERR_OK) {
        halt();
        return rc;
    }
    pvr_irq_clear();
    gpu.stalls = 0;
    gpu.seen_executed = 0;
    gpu.used_ns = timer_ns();
    pvr_cmd_open(&gpu.cmd, &gpu.fw, &around.cmd);
    around.irq(true);
    return KERR_OK;
}

static int power_up_and_run(void) {
    int rc = pvr_power_on(&tree, around.sleep_until);
    return rc != KERR_OK ? rc : run();
}

static void forget(void) {
    gpu.up = false;
    gpu.asleep = false;
    pvr_fw_free(&gpu.fw);
    drop_the_firmware();
}

static int start(void) {
    uint64_t t0 = timer_ns(), t1, t2, t3;
    int rc = pvr_power_on(&tree, around.sleep_until);
    if (rc != KERR_OK) {
        return rc;
    }
    t1 = timer_ns();
    between_steps();
    rc = pvr_regs_map(GPU_BASE, GPU_BYTES);
    rc = rc != KERR_OK ? rc : who_is_it();
    rc = rc != KERR_OK ? rc : make_the_firmware();
    t2 = timer_ns();
    if (rc != KERR_OK) {
        pvr_power_off();
        return rc;
    }
    between_steps();
    rc = run();
    t3 = timer_ns();
    klog_kept("pvr: started in %llu us: power %llu (its 50 ms settle asleep), firmware %llu, run %llu\n",
              (unsigned long long)((t3 - t0) / 1000u), (unsigned long long)((t1 - t0) / 1000u),
              (unsigned long long)((t2 - t1) / 1000u), (unsigned long long)((t3 - t2) / 1000u));
    if (rc != KERR_OK) {
        forget();
        return rc;
    }
    gpu.up = true;
    return KERR_OK;
}

static int reset(void) {
    int rc;
    if (!gpu.asleep) {
        halt();
    }
    around.lost();
    gpu.resets++;
    rc = pvr_fw_make_again(&gpu.fw);
    rc = rc != KERR_OK ? rc : power_up_and_run();
    if (rc != KERR_OK) {
        kprintf("pvr: the GPU does not come back (rc %d)\n", rc);
    }
    gpu.asleep = rc != KERR_OK;
    return rc;
}

static int go_to_sleep(void) {
    int rc = pvr_cmd_quiesce(&gpu.cmd);
    if (rc != KERR_OK) {
        kprintf("pvr: the firmware does not let go (rc %d)\n", rc);
        (void)reset();
        return rc;
    }
    halt();
    gpu.asleep = true;
    gpu.sleeps++;
    return KERR_OK;
}

static int wake_up(void) {
    int rc = power_up_and_run();
    if (rc != KERR_OK) {
        return reset();
    }
    gpu.asleep = false;
    return KERR_OK;
}

/* ── for others ─────────────────────────────────────────────────────────── */

/* One at a time: each of them sleeps in between. Killed then, it finishes:
 * otherwise the GPU would be busy for ever. */
static int alone(int (*fn)(void)) {
    int rc;
    if (gpu.busy) {
        return KERR_BUSY;
    }
    gpu.busy = true;
    around.cmd.hold(1);
    rc = fn();
    around.cmd.hold(-1);
    gpu.busy = false;
    around.settled();
    return rc;
}

int pvr_gpu_start(const struct fdt *fdt, const struct pvr_ports *ports) {
    if (gpu.busy || gpu.up) {
        return gpu.busy ? KERR_BUSY : KERR_OK;
    }
    around = *ports;
    tree = *fdt;
    return alone(start);
}

/* `pvr_gpu_get` waits while this runs, so nobody becomes a user meanwhile. */
static int stop(void) {
    if (!gpu.asleep) {
        (void)pvr_cmd_quiesce(&gpu.cmd); /* if it can: it is halted in any case */
        halt();
    }
    forget();
    return KERR_OK;
}

int pvr_gpu_stop(void) {
    return gpu.users != 0 ? KERR_BUSY : gpu.up ? alone(stop) : gpu.busy ? KERR_BUSY : KERR_OK;
}

int pvr_gpu_sleep(void) {
    return !gpu.up ? KERR_NODEV : gpu.asleep ? KERR_OK : alone(go_to_sleep);
}

int pvr_gpu_wake(void) {
    return !gpu.up ? KERR_NODEV : !gpu.asleep ? KERR_OK : alone(wake_up);
}

static int rewind(void) {
    return pvr_fw_make_again(&gpu.fw);
}

int pvr_gpu_rewind(void) {
    return !gpu.up ? KERR_NODEV : !gpu.asleep ? KERR_INVAL : alone(rewind);
}

int pvr_gpu_reset(const char *why) {
    if (!gpu.up || gpu.busy) {
        return gpu.busy ? KERR_BUSY : KERR_NODEV;
    }
    kprintf("pvr: starting the GPU anew: %s\n", why);
    return alone(reset);
}

#define LOOK_AGAIN_NS 1000000ull
#define CLEANUPS_MAX 100u

static void wait_while_busy(void) {
    while (gpu.busy) {
        around.sleep_until(timer_ns() + LOOK_AGAIN_NS);
    }
}

bool pvr_gpu_has_room(void) {
    return !gpu.busy && pvr_cmd_has_room(&gpu.cmd);
}

void pvr_gpu_give(const struct rogue_fwif_kccb_cmd *cmd) {
    uint32_t slot;
    gpu.used_ns = timer_ns();
    pvr_cmd_give(&gpu.cmd, cmd, &slot);
}

/* Any other command, and its answer (pvr_cmd_run): wakes the GPU first, and
 * waits while it is reset. */
static int pvr_gpu_run(const struct rogue_fwif_kccb_cmd *cmd, uint32_t *answer) {
    int rc = KERR_BUSY;
    while (rc == KERR_BUSY) {
        wait_while_busy();
        rc = pvr_gpu_wake();
    }
    gpu.used_ns = timer_ns();
    return rc != KERR_OK ? rc : pvr_cmd_run(&gpu.cmd, cmd, answer);
}

/* It may say that it is not done with the object yet. Nothing uses it any
 * more, so that passes. */
void pvr_gpu_clean_up(uint32_t type, uint32_t address) {
    struct rogue_fwif_kccb_cmd cmd = {.cmd_type = ROGUE_FWIF_KCCB_CMD_CLEANUP};
    uint32_t answer = ROGUE_FWIF_KCCB_RTN_SLOT_CLEANUP_BUSY;
    int rc = KERR_OK;
    cmd.cmd_data.cleanup_data.cleanup_type = (enum rogue_fwif_cleanup_type)type;
    cmd.cmd_data.cleanup_data.cleanup_data.context_fw_addr = address; /* all of them are in this place */
    for (uint32_t i = 0; i < CLEANUPS_MAX && rc == KERR_OK && (answer & ROGUE_FWIF_KCCB_RTN_SLOT_CLEANUP_BUSY) != 0; i++) {
        rc = pvr_gpu_run(&cmd, &answer);
    }
    if (rc != KERR_OK || (answer & ROGUE_FWIF_KCCB_RTN_SLOT_CLEANUP_BUSY) != 0) {
        kprintf("pvr: the firmware keeps an object of type %u at %08x (rc %d, %x)\n", type, address, rc, answer);
    }
}

int pvr_gpu_get(void) {
    wait_while_busy();
    if (!gpu.up) {
        return KERR_IO;
    }
    gpu.users++;
    return KERR_OK;
}

void pvr_gpu_put(void) {
    gpu.users--;
}

void pvr_gpu_forget_tables(void) {
    int rc = pvr_cmd_forget_tables(&gpu.cmd);
    if (rc == KERR_OK || (rc == KERR_IO && !gpu.busy)) {
        return; /* told; or it is off */
    }
    if (rc != KERR_IO) {
        (void)pvr_gpu_reset("it does not forget its page tables");
    }
    wait_while_busy();
}

/* ── is it alive? ───────────────────────────────────────────────────────── */

static void crashed(const char *why) {
    if (around.crashed != NULL) {
        around.crashed(why);
    }
    (void)pvr_gpu_reset(why);
}

static bool stopped_itself(void) {
    const volatile struct rogue_fwif_tracebuf *t = pvr_fw_cpu(&gpu.fw, PVR_FW_TRACE_CTL);
    char line[PVR_FWTRACE_LINE];
    if (!pvr_fwtrace_assert(&t->tracebuf[0], line, sizeof line)) {
        return false;
    }
    kprintf("pvr: firmware: %s", line);
    return true;
}

/* Commands wait, and none was done since the last look. An idle firmware gets
 * one to do, whose answer nobody waits for. */
static bool stalled(void) {
    const struct rogue_fwif_kccb_cmd check = {.cmd_type = ROGUE_FWIF_KCCB_CMD_HEALTH_CHECK};
    const volatile struct rogue_fwif_osdata *os = pvr_fw_cpu(&gpu.fw, PVR_FW_OSDATA);
    uint32_t executed = os->kccb_cmds_executed, slot;
    if (executed != gpu.seen_executed) {
        gpu.seen_executed = executed;
        gpu.stalls = 0;
    } else if (pvr_ccb_waiting(&gpu.fw.to) != 0) {
        gpu.stalls++;
    } else {
        (void)pvr_cmd_send(&gpu.cmd, &check, &slot); /* there is room, so it does not wait */
    }
    return gpu.stalls >= STALLS_MAX;
}

void pvr_gpu_look_after(void) {
    if (!gpu.up || gpu.asleep || gpu.busy) {
        return;
    }
    if (stopped_itself()) {
        crashed("its firmware stopped itself");
    } else if (stalled()) {
        crashed("its firmware does not answer");
    } else if (gpu.cmd.restart_wanted) {
        crashed("its firmware asked for it");
    }
}

bool pvr_gpu_irq_is_ours(void) {
    return gpu.cmd.open && pvr_irq_pending() != 0;
}

void pvr_gpu_irq(void) {
    while (pvr_gpu_irq_is_ours()) {
        pvr_irq_clear();
        pvr_cmd_interrupt(&gpu.cmd);
    }
}
