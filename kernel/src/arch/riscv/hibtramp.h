/* hibtramp — the restore of a hibernation image, after the booting kernel
 * has let go (plan S1.5).
 *
 * The booting kernel copies `hib_trampoline_start` .. `hib_trampoline_end` into
 * a page no saved page goes to, and starts the hart that took the snapshot
 * there through SBI HSM — so it runs with translation off, at a physical
 * address, with the plan's address in a1:
 *
 *   1. copies every page from where the booting kernel read it to where the
 *      saved kernel had it (`pairs`, physical, 4 KiB each) — over the booting
 *      kernel itself, which is why nothing of it may be needed after;
 *   2. loads the saved context (`ctx`, now in place) and puts the saved
 *      kernel's table in `satp`, with `stvec` at `hib_resume_landing`: the
 *      first fetch faults there, translated, and it returns from
 *      `hib_save_context` a second time with 1.
 *
 * When the snapshot's hart is the booting one, another hart runs
 * `hib_relay` first: it waits for the booting hart to stop, starts it at the
 * trampoline, and stops itself. */
#ifndef MINIKERN_ARCH_RISCV_HIBTRAMP_H
#define MINIKERN_ARCH_RISCV_HIBTRAMP_H

#include <stdint.h>

/* The plan, in a page no saved page goes to. Offsets are the assembler's. */
struct hib_plan {
    uint64_t pairs;      /* physical: `count` pairs of (from, to) */
    uint64_t count;
    uint64_t ctx;        /* physical: the saved `struct hib_context` */
    uint64_t satp;       /* the saved kernel's */
    uint64_t landing;    /* virtual, in the saved kernel: hib_resume_landing */
    uint64_t trampoline; /* physical: where the trampoline was copied */
    uint64_t target;     /* the hart to restore on (for the relay) */
};

extern const char hib_trampoline_start[], hib_trampoline_end[];
extern const char hib_relay_entry[]; /* inside the copied range */
void hib_resume_landing(void);

#endif
