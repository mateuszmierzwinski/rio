#include "arch/riscv/sbifw.h"

#include "arch/riscv/sbi.h"
#include "arch/riscv/smp.h"

#define SBI_EXT_PMU 0x504D55 /* "PMU" */
enum {
    PMU_NUM_COUNTERS = 0,
    PMU_COUNTER_GET_INFO = 1,
    PMU_COUNTER_CONFIG_MATCHING = 2,
    PMU_COUNTER_STOP = 4,
    PMU_COUNTER_FW_READ = 5,
};
#define FIRMWARE_EVENT(code) ((long)((0xFul << 16) | (code)))
#define CLEARED_AND_STARTED 0x6 /* SBI_PMU_CFG_FLAG_CLEAR_VALUE | _AUTO_START */
#define STOPPED_AND_LET_GO 0x1  /* SBI_PMU_STOP_FLAG_RESET */

enum { LOADS, STORES, KINDS };
static const long events[KINDS] = {FIRMWARE_EVENT(0), FIRMWARE_EVENT(1)};

enum { NOT_ASKED, COUNTING, REFUSED };

static struct {
    uint32_t state;
    long counter[KINDS];
    long refusal;
    uint64_t notes;
    uint64_t passed; /* timer interrupts since the boot: the counters are read at one in NOTE_EVERY */
    uint64_t seen[KINDS];
} __attribute__((aligned(64))) harts[SMP_MAX_HARTS];

/* The firmware's own counters, as a mask: those whose description says "firmware" (its top bit).
 * **The hardware's are never named**: the first of them is the cycle counter, and stopping it stops
 * `rdcycle`, by which the kernel lock times its holds, lets others in after half a millisecond and
 * finds a stuck hart. Naming every counter did exactly that on every hart from 2026-12-27 until this
 * was found the day after (the lock's hold times read 0). */
static long firmware_counters(void) {
    long counters = sbi_call(SBI_EXT_PMU, PMU_NUM_COUNTERS, 0, 0, 0, 0).value;
    long mask = 0;
    for (long i = 0; i < counters && i < 64; i++) {
        struct sbi_ret info = sbi_call(SBI_EXT_PMU, PMU_COUNTER_GET_INFO, i, 0, 0, 0);
        if (info.error == 0 && info.value < 0) {
            mask |= (long)(1ul << i);
        }
    }
    return mask;
}

/* Asks the firmware for a counter of each kind for this hart, cleared and
 * running. Any of the firmware's own will do (it picks one for a firmware
 * event); a mask that names one it has not is refused. */
static void ask(uint32_t me) {
    long any = firmware_counters();
    if (any == 0) {
        harts[me].state = REFUSED, harts[me].refusal = -1;
        return;
    }
    /* **Whatever this hart counted with before is let go first.** The boot
     * hart notes its counters once before it knows its place among the harts
     * (as place 0) and again after: the firmware then had two counters of
     * each kind for it, counted in the first, and the second, the one read
     * from then on, stood at zero (a sixth of a load went uncounted). */
    (void)sbi_call(SBI_EXT_PMU, PMU_COUNTER_STOP, 0, any, STOPPED_AND_LET_GO, 0);
    harts[me].state = COUNTING;
    for (uint32_t k = 0; k < KINDS; k++) {
        struct sbi_ret r = sbi_call(SBI_EXT_PMU, PMU_COUNTER_CONFIG_MATCHING, 0, any, CLEARED_AND_STARTED, events[k]);
        if (r.error != 0) {
            harts[me].state = REFUSED, harts[me].refusal = r.error;
            return;
        }
        harts[me].counter[k] = r.value;
    }
}

/* A hart's counters are read at its timer interrupts, but not at every one: a read is two calls into
 * the firmware, and a busy desktop takes four thousand timer interrupts a second. Once in 64 is still
 * many times a second on a hart that runs anything. */
#define NOTE_EVERY 64u

void sbifw_note(void) {
    uint32_t me = smp_hart_index();
    if (me >= SMP_MAX_HARTS) {
        return;
    }
    if (harts[me].state == COUNTING && ++harts[me].passed % NOTE_EVERY != 0u) {
        return;
    }
    if (harts[me].state == NOT_ASKED) {
        ask(me);
    }
    for (uint32_t k = 0; k < KINDS && harts[me].state == COUNTING; k++) {
        struct sbi_ret r = sbi_call(SBI_EXT_PMU, PMU_COUNTER_FW_READ, harts[me].counter[k], 0, 0, 0);
        if (r.error == 0) {
            harts[me].seen[k] = (uint64_t)r.value;
        } else {
            harts[me].refusal = r.error;
        }
    }
    harts[me].notes++;
}

void sbifw_counts_of(uint32_t hart_index, struct sbifw_counts *out) {
    *out = (struct sbifw_counts){0};
    if (hart_index < SMP_MAX_HARTS) {
        out->refusal = harts[hart_index].refusal, out->state = harts[hart_index].state;
        out->notes = harts[hart_index].notes;
    }
    if (hart_index < SMP_MAX_HARTS && harts[hart_index].state == COUNTING) {
        out->counted = true, out->loads = harts[hart_index].seen[LOADS], out->stores = harts[hart_index].seen[STORES];
    }
}

void sbifw_firmware(struct sbifw_firmware *out) {
    out->spec = sbi_call(SBI_EXT_BASE, 0, 0, 0, 0, 0).value;
    out->implementer = sbi_call(SBI_EXT_BASE, 1, 0, 0, 0, 0).value;
    out->version = sbi_call(SBI_EXT_BASE, 2, 0, 0, 0, 0).value;
    out->has_pmu = sbi_call(SBI_EXT_BASE, 3, SBI_EXT_PMU, 0, 0, 0).value;
}
