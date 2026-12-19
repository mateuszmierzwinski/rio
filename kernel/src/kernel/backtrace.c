/* backtrace — see backtrace.h. */
#include "kernel/backtrace.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/layout.h"
#include "arch/riscv/mmu.h"
#include "arch/riscv/pgtable.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/trap.h"
#include "core/console.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "core/ksyms.h"
#include "core/unwind.h"
#include "kernel/kdl.h"
#include "kernel/sched.h"
#include "lib/kfmt.h"

#define SSTATUS_SPP 0x100ull

/* The table (toolchain/ksyms.sh) and the image it must describe. */
extern const uint32_t ksyms_count, ksyms_text_end;
extern const struct ksym ksyms_entries[];
extern const char ksyms_names[];
extern const char __kernel_start[], __text_end[], trap_returned[];

static struct ksyms symbols;

static void say_call(uint32_t n, uint64_t pc, bool exact) {
    char line[160];
    const char *name = "?";
    uint32_t into = 0;
    /* A return address may be the first byte of the next function, after a
     * call that never returns: it is the call that is named. */
    uint64_t asked = exact ? pc : pc - 1u;
    (void)ksyms_find(&symbols, asked, &name, &into);
    (void)kfmt_snprintf(line, sizeof line, "bt n=%u pc=0x%llx at=%s+0x%x\n", n,
                        (unsigned long long)pc, name, into + (exact ? 0u : 1u));
    kdl_io_puts(line);
}

static void visit(void *self, uint64_t pc, bool exact) {
    say_call((*(uint32_t *)self)++, pc, exact);
}

/* A word of the kernel's own memory; never a device's, whose reads act. */
static bool read_word(void *self, uint64_t address, uint64_t *value) {
    phys_t phys = 0;
    uint64_t prot = 0, size = 0;
    bool device = address >= DEVICE_MAP_BASE && address < DEVICE_MAP_END;
    (void)self;
    if (address < KERNEL_VIRT_BASE || (address & 7u) != 0 || device ||
        !pgtable_lookup(mmu_kernel_table(), address, &phys, &prot, &size)) {
        return false;
    }
    *value = *(const volatile uint64_t *)(uintptr_t)address;
    return true;
}

static bool is_trap_return(void *self, uint64_t pc) {
    (void)self;
    return pc == (uint64_t)(uintptr_t)trap_returned;
}

static bool interrupted_by(void *self, uint64_t frame, struct unwind_at *at) {
    uint64_t status = 0;
    if (!read_word(self, frame + offsetof(struct trapframe, sstatus), &status) ||
        !read_word(self, frame + offsetof(struct trapframe, sepc), &at->pc) ||
        !read_word(self, frame + offsetof(struct trapframe, x) + 8u * 8u, &at->fp)) {
        return false;
    }
    if ((status & SSTATUS_SPP) == 0) {
        char line[64];
        (void)kfmt_snprintf(line, sizeof line, "user pc=0x%llx\n", (unsigned long long)at->pc);
        kdl_io_puts(line);
        return false;
    }
    return true;
}

static void walk(struct unwind_at at, uint64_t low) {
    uint32_t n = 0;
    const struct unwind_ports ports = {.self = &n,
                                       .read = read_word,
                                       .trap = interrupted_by,
                                       .is_trap_return = is_trap_return,
                                       .visit = visit};
    (void)unwind_walk(at, low, &ports);
}

static void walk_frame(uint64_t fp) {
    walk((struct unwind_at){.fp = fp}, fp - 16u);
}

void backtrace_of_panic(const struct trapframe *tf) {
    static bool begun;
    if (!begun) {
        begun = true; /* a broken stack must not make this a loop */
        walk((struct unwind_at){.pc = tf->sepc, .fp = tf->x[8]}, (uint64_t)(uintptr_t)tf);
    }
}

/* ── the command ────────────────────────────────────────────────────────── */

static int refuse(const char *why) {
    kdl_io_puts("error=");
    kdl_io_puts(why);
    kdl_io_puts("\n");
    return 1;
}

static bool decimal(const char *s, uint64_t *out) {
    *out = 0;
    for (; *s >= '0' && *s <= '9' && *out < UINT64_MAX / 100u; s++) {
        *out = *out * 10u + (uint64_t)(*s - '0');
    }
    return *s == '\0';
}

static int of_hart(uint64_t hart) {
    uint64_t fp = hart < SMP_MAX_HARTS ? kdl_frame_of((uint32_t)hart) : 0;
    if (fp == 0) {
        return refuse("that-hart-is-not-parked");
    }
    walk_frame(fp);
    return 0;
}

int backtrace_of_thread(uint64_t tid) {
    struct sched_thread_info t;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (!sched_describe_slot(i, &t) || t.tid != tid) {
            continue;
        }
        if (!t.running) {
            walk((struct unwind_at){.pc = t.resumes_at, .fp = t.resumes_fp}, t.ksp);
            return t.resumes_at != 0 ? 0 : refuse("its-stack-pointer-is-not-on-its-stack");
        }
        if (t.hart == smp_hart_index()) {
            walk_frame((uint64_t)(uintptr_t)__builtin_frame_address(0));
            return 0;
        }
        return of_hart(t.hart);
    }
    return refuse("no-such-thread");
}

static int cmd_bt(int argc, char **argv, void *ctx) {
    uint64_t n = 0;
    (void)ctx;
    if (argc == 1) {
        walk_frame((uint64_t)(uintptr_t)__builtin_frame_address(0));
        return 0;
    }
    if (argc == 2 && decimal(argv[1], &n)) {
        return backtrace_of_thread(n);
    }
    if (argc == 3 && argv[1][0] == 'h' && decimal(argv[2], &n)) {
        return of_hart(n);
    }
    return refuse("usage:bt_[tid|hart_<n>]");
}

void backtrace_install(void) {
    uint64_t end = (uint64_t)(uintptr_t)__text_end - (uint64_t)(uintptr_t)__kernel_start;
    symbols = (struct ksyms){.base = (uint64_t)(uintptr_t)__kernel_start,
                             .text_end = ksyms_text_end,
                             .count = ksyms_text_end == end ? ksyms_count : 0u,
                             .entries = ksyms_entries,
                             .names = ksyms_names};
    if (symbols.count == 0) {
        kprintf("kdl: no symbol table for this image; bt gives addresses\n");
    }
    (void)kdl_add_command("bt", "bt [tid | hart <n>]: the calls that led there", cmd_bt, NULL);
}
