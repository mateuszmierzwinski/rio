#pragma once
/* What the firmware did in a hart's place, as the firmware counts it.
 *
 * **A load or store that is not aligned is not done by the JH7110's U74.**
 * It traps to the firmware, which does it a byte at a time and returns:
 * some thousands of cycles for what an aligned access does in one. Nothing
 * in the kernel sees the trap. The firmware counts them (SBI's PMU
 * extension, its "firmware events"), a counter for each hart, and this
 * reads them: found 2026-12-27, when Firefox's baseline interpreter turned
 * out to read every operand of its bytecode at an odd address and ran nine
 * times slower than the plain interpreter for it.
 *
 * A hart asks for its counters the first time it notes them, and notes them
 * at its timer interrupts; `/proc/misaligned` shows what each has noted. A
 * hart that takes no interrupt for a while shows an old figure for as long. */
#include <stdbool.h>
#include <stdint.h>

struct sbifw_counts {
    bool counted;    /* false: the firmware gave this hart no such counters */
    long refusal;    /* the firmware's error when it gave none, or to the last reading that failed */
    uint32_t state;  /* 0: the hart has not asked yet, 1: counting, 2: refused */
    uint64_t notes;  /* how many times the hart has noted its counters */
    uint64_t loads;  /* misaligned loads done by the firmware */
    uint64_t stores; /* misaligned stores */
};

/* This hart's counters into what is kept for it. Two calls into the
 * firmware; from a place a hart passes now and then, with interrupts off. */
void sbifw_note(void);

/* The firmware as it describes itself: the SBI specification's version
 * (major in the top bits, minor in the low 24), who implements it and in
 * which version, and whether it has the PMU extension at all. */
struct sbifw_firmware {
    long spec, implementer, version, has_pmu;
};
void sbifw_firmware(struct sbifw_firmware *out);

/* What the hart at `hart_index` last noted. */
void sbifw_counts_of(uint32_t hart_index, struct sbifw_counts *out);
