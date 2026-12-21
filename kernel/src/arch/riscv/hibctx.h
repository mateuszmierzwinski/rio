/* hibctx — where a hibernated kernel resumes (plan S1.4, S1.5).
 *
 * `setjmp` and `longjmp` for the kernel: `hib_save_context` keeps the
 * callee-saved registers, the stack pointer and the return address, and
 * answers 0; `hib_load_context`, after a restore has put every page back,
 * returns from that same call a second time with its value. Linux's
 * `swsusp_arch_suspend` and `swsusp_arch_resume` are the same pair.
 *
 * Nothing is kept of `tp` (the hart this runs on, which may differ after a
 * restore), of interrupts, or of `satp`: the caller saves its context in a
 * kernel thread on the kernel's table, and the restore sets those itself. */
#ifndef MINIKERN_ARCH_RISCV_HIBCTX_H
#define MINIKERN_ARCH_RISCV_HIBCTX_H

#include <stdbool.h>
#include <stdint.h>

/* ra, sp, s0 to s11. */
struct hib_context {
    uint64_t regs[14];
};

/* 0 now; the value `hib_load_context` gives, when that returns here. */
long hib_save_context(struct hib_context *c);

/* Returns from `c`'s `hib_save_context` with `value`. Never returns. */
__attribute__((noreturn)) void hib_load_context(const struct hib_context *c, long value);

/* This hart's interrupts off; answers whether they were on, for
 * `hib_interrupts_back`. The snapshot is taken with them off. */
static inline bool hib_interrupts_off(void) {
    uint64_t was;
    __asm__ volatile("csrrci %0, sstatus, 2" : "=r"(was) : : "memory");
    return (was & 2u) != 0;
}

static inline void hib_interrupts_back(bool were_on) {
    if (were_on) {
        __asm__ volatile("csrsi sstatus, 2" : : : "memory");
    }
}

#endif
