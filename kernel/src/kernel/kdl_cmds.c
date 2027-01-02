/* kdl_cmds — see kdl_cmds.h. */
#include "kernel/kdl_cmds.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/pgtable.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "core/klog.h"
#include "kernel/backtrace.h"
#include "kernel/irq.h"
#include "kernel/kdl.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define MEM_MOST 4096u
#define DMESG_LINES 40u

static char line[256];

/* One record: what `fmt` says, and a newline. */
#define RECORD(...)                                          \
    do {                                                     \
        (void)kfmt_snprintf(line, sizeof line, __VA_ARGS__); \
        kdl_io_puts(line);                                   \
        kdl_io_puts("\n");                                   \
    } while (0)

static int refuse(const char *why) {
    RECORD("error=%s", why);
    return 1;
}

/* A number as a person types it: 0x for hexadecimal, or decimal. */
static bool number(const char *s, uint64_t *out) {
    uint64_t v = 0, base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        s += 2;
    }
    if (*s == '\0') {
        return false;
    }
    for (; *s != '\0'; s++) {
        uint64_t d = *s >= '0' && *s <= '9' ? (uint64_t)(*s - '0')
                     : (*s | 0x20) >= 'a' && (*s | 0x20) <= 'f' ? (uint64_t)((*s | 0x20) - 'a' + 10)
                                                               : 99u;
        if (d >= base || v > (UINT64_MAX - d) / base) {
            return false;
        }
        v = v * base + d;
    }
    *out = v;
    return true;
}

/* ── threads and processes ──────────────────────────────────────────────── */

static void thread_record(const struct sched_thread_info *t) {
    RECORD("thread tid=%llu pid=%u name=\"%s\" state=%s hart=%u nice=%d rt=%u vruntime_ms=%llu cpu_ms=%llu "
           "deadline_ms=%lld pc=0x%llx",
           (unsigned long long)t->tid, t->pid, t->name, t->state, t->hart, t->nice, t->rt_priority,
           (unsigned long long)(t->vruntime / 1000000u), (unsigned long long)(t->cpu_ns / 1000000u),
           t->deadline_ns == 0 ? -1LL : (long long)(t->deadline_ns / 1000000u),
           (unsigned long long)(t->user != NULL ? t->user->sepc : 0));
}

static int cmd_threads(int argc, char **argv, void *ctx) {
    struct sched_thread_info t;
    (void)argc;
    (void)argv;
    (void)ctx;
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (sched_describe_slot(i, &t)) {
            thread_record(&t);
        }
    }
    return 0;
}

/* The region of its process a user address lies in, and how far into the
 * region's file that is: with the file's symbols, the function a thread that
 * spins is in. (A process's `/proc` maps stop at 4 KiB, long before a large
 * library's line.) Nothing for an address in no region. */
static void where_in_its_process(uint32_t pid, const char *what, uint64_t address) {
    const struct uproc *p = pid != 0 ? uspace_by_pid(pid) : NULL;
    const struct vma *v = p != NULL && address != 0 ? vma_find(&p->vmas, (virt_t)address) : NULL;
    if (v != NULL) {
        RECORD("region of=%s start=0x%llx end=0x%llx file_offset=0x%llx in_file=0x%llx file=%u", what,
               (unsigned long long)v->start, (unsigned long long)v->end, (unsigned long long)v->offset,
               (unsigned long long)(v->offset + (address - v->start)), v->file != NULL ? 1u : 0u);
    }
}

static int cmd_thread(int argc, char **argv, void *ctx) {
    struct sched_thread_info t;
    uint64_t tid = 0;
    (void)ctx;
    if (argc != 2 || !number(argv[1], &tid)) {
        return refuse("usage:thread_<tid>");
    }
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (!sched_describe_slot(i, &t) || t.tid != tid) {
            continue;
        }
        thread_record(&t);
        RECORD("kernel sp=0x%llx resumes=0x%llx wait=0x%llx", (unsigned long long)t.ksp,
               (unsigned long long)t.resumes_at, (unsigned long long)t.waits_on);
        for (uint32_t r = 0; t.user != NULL && r < 32u; r += 4u) {
            const uint64_t *x = &t.user->x[r];
            /* x0 reads zero: its slot of the frame is the trap entry's own (a cycle count, trap_entry.S). */
            RECORD("user x%u=0x%llx x%u=0x%llx x%u=0x%llx x%u=0x%llx", r, (unsigned long long)(r == 0u ? 0u : x[0]),
                   r + 1u, (unsigned long long)x[1], r + 2u, (unsigned long long)x[2], r + 3u,
                   (unsigned long long)x[3]);
        }
        where_in_its_process(t.pid, "pc", t.user != NULL ? t.user->sepc : 0);
        where_in_its_process(t.pid, "ra", t.user != NULL ? t.user->x[1] : 0);
        return backtrace_of_thread(tid);
    }
    return refuse("no-such-thread");
}

static int cmd_procs(int argc, char **argv, void *ctx) {
    uint32_t pid;
    (void)argc;
    (void)argv;
    (void)ctx;
    for (uint32_t i = 0; (pid = uspace_pid_at(i)) != UINT32_MAX; i++) {
        const struct uproc *p = pid != 0 ? uspace_by_pid(pid) : NULL;
        if (p != NULL) {
            RECORD("proc pid=%u ppid=%u name=\"%s\" uid=%u threads=%u regions=%u zombie=%u cpu_ms=%llu",
                   p->pid, p->parent_pid, p->name, p->uid, sched_threads_of(p), p->vmas.n,
                   p->zombie ? 1u : 0u, (unsigned long long)(p->cpu_ns / 1000000u));
        }
    }
    return 0;
}

/* ── the kernel's own record ────────────────────────────────────────────── */

/* One record a line; its `text` is all that follows, quotes included. */
static void put_lines(char *text) {
    while (*text != '\0') {
        char *end = text;
        while (*end != '\0' && *end != '\n') {
            end++;
        }
        kdl_io_puts("log text=");
        if (*end == '\n') {
            *end++ = '\0';
        }
        kdl_io_puts(text);
        kdl_io_puts("\n");
        text = end;
    }
}

static int cmd_dmesg(int argc, char **argv, void *ctx) {
    static char text[32768];
    uint64_t want = DMESG_LINES;
    uint32_t n, from, lines = 0;
    (void)ctx;
    if (argc > 2 || (argc == 2 && !number(argv[1], &want))) {
        return refuse("usage:dmesg_[lines]");
    }
    n = klog_tail(text, sizeof text - 1u);
    text[n] = '\0';
    for (from = n; from > 0; from--) {
        lines += text[from - 1u] == '\n' ? 1u : 0u;
        if (lines > want) {
            break;
        }
    }
    put_lines(text + from);
    return 0;
}

static bool irq_record(uint32_t source, const char *name, uint64_t taken) {
    RECORD("irq source=%u name=\"%s\" taken=%llu", source, name, (unsigned long long)taken);
    return true;
}

static int cmd_irqs(int argc, char **argv, void *ctx) {
    (void)argc;
    (void)argv;
    (void)ctx;
    irq_each(irq_record);
    RECORD("total taken=%llu unclaimed=%llu", (unsigned long long)irq_count(),
           (unsigned long long)irq_spurious());
    return 0;
}

static int cmd_timers(int argc, char **argv, void *ctx) {
    uint64_t now = timer_ns(), beat = timer_housekeeping_due();
    struct sched_thread_info t;
    (void)argc;
    (void)argv;
    (void)ctx;
    RECORD("clock now_us=%llu beats=%u beat_in_us=%lld", (unsigned long long)(now / 1000u),
           timer_housekeeping_beats(), beat == 0 ? -1LL : (long long)(beat - now) / 1000);
    for (uint32_t i = 0; i < SCHED_MAX_THREADS; i++) {
        if (sched_describe_slot(i, &t) && t.deadline_ns != 0) {
            RECORD("sleeper tid=%llu name=\"%s\" in_us=%lld", (unsigned long long)t.tid, t.name,
                   (long long)(t.deadline_ns - now) / 1000);
        }
    }
    return 0;
}

/* ── memory and registers ───────────────────────────────────────────────── */

/* Where the kernel reaches an address: itself when it is a virtual one that
 * is mapped, or a physical one through the kernel's map of memory and
 * devices. NULL when nothing is there. */
static volatile uint8_t *reach(uint64_t address) {
    phys_t phys = 0;
    uint64_t prot = 0, size = 0;
    const uint8_t *at = (const uint8_t *)(uintptr_t)address;
    if (address < USER_TOP) {
        at = mmu_device_at((phys_t)address);
        at = at != NULL ? at : mmu_phys_to_virt((phys_t)address);
    }
    return pgtable_lookup(mmu_kernel_table(), (virt_t)(uintptr_t)at, &phys, &prot, &size)
               ? (volatile uint8_t *)(uintptr_t)at
               : NULL;
}

static int cmd_mem(int argc, char **argv, void *ctx) {
    uint64_t at = 0, n = 0;
    (void)ctx;
    if (argc != 3 || !number(argv[1], &at) || !number(argv[2], &n)) {
        return refuse("usage:mem_<address>_<bytes>");
    }
    n = n > MEM_MOST ? MEM_MOST : n;
    at &= ~7ull;
    for (uint64_t i = 0; i < n; i += 16u) {
        const volatile uint8_t *p = reach(at + i), *q = reach(at + i + 8u);
        if (p == NULL || q == NULL) {
            return refuse("not-mapped");
        }
        RECORD("mem at=0x%llx w0=0x%016llx w8=0x%016llx", (unsigned long long)(at + i),
               (unsigned long long)*(const volatile uint64_t *)p,
               (unsigned long long)*(const volatile uint64_t *)q);
    }
    return 0;
}

/* A register's address and access size from a command's words. */
static const char *register_at(const char *address, const char *size, volatile uint8_t **p,
                               uint64_t *bytes) {
    uint64_t at = 0;
    *bytes = 4;
    if (!number(address, &at) || (size != NULL && !number(size, bytes))) {
        return "not-a-number";
    }
    if ((*bytes != 1 && *bytes != 2 && *bytes != 4 && *bytes != 8) || at % *bytes != 0) {
        return "bad-size-or-alignment";
    }
    *p = reach(at);
    return *p == NULL ? "not-mapped" : NULL;
}

static uint64_t load(const volatile uint8_t *p, uint64_t bytes) {
    switch (bytes) {
    case 1:
        return *p;
    case 2:
        return *(const volatile uint16_t *)p;
    case 4:
        return *(const volatile uint32_t *)p;
    default:
        return *(const volatile uint64_t *)p;
    }
}

/* Writes it, and waits until the device has it. */
static void store(volatile uint8_t *p, uint64_t bytes, uint64_t value) {
    switch (bytes) {
    case 1:
        *p = (uint8_t)value;
        break;
    case 2:
        *(volatile uint16_t *)p = (uint16_t)value;
        break;
    case 4:
        *(volatile uint32_t *)p = (uint32_t)value;
        break;
    default:
        *(volatile uint64_t *)p = value;
        break;
    }
    __asm__ volatile("fence iorw, iorw" : : : "memory");
}

static int cmd_read(int argc, char **argv, void *ctx) {
    volatile uint8_t *p = NULL;
    uint64_t bytes = 0;
    const char *wrong;
    (void)ctx;
    if (argc != 2 && argc != 3) {
        return refuse("usage:r_<address>_[1|2|4|8]");
    }
    wrong = register_at(argv[1], argc == 3 ? argv[2] : NULL, &p, &bytes);
    if (wrong != NULL) {
        return refuse(wrong);
    }
    RECORD("reg at=%s value=0x%llx size=%llu", argv[1], (unsigned long long)load(p, bytes),
           (unsigned long long)bytes);
    return 0;
}

static int cmd_write(int argc, char **argv, void *ctx) {
    volatile uint8_t *p = NULL;
    uint64_t bytes = 0, value = 0;
    const char *wrong;
    (void)ctx;
    if ((argc != 4 && argc != 5) || argv[1][0] != '!' || argv[1][1] != '\0' ||
        !number(argv[3], &value)) {
        return refuse("usage:w_!_<address>_<value>_[1|2|4|8]");
    }
    wrong = register_at(argv[2], argc == 5 ? argv[4] : NULL, &p, &bytes);
    if (wrong != NULL) {
        return refuse(wrong);
    }
    store(p, bytes, value);
    RECORD("reg at=%s wrote=0x%llx size=%llu", argv[2], (unsigned long long)value,
           (unsigned long long)bytes);
    return 0;
}

void kdl_cmds_install(void) {
    static const struct {
        const char *name, *help;
        kdl_fn fn;
    } all[] = {{"threads", "every thread", cmd_threads},
               {"thread", "thread <tid>: one, with its user registers", cmd_thread},
               {"procs", "every process", cmd_procs},
               {"dmesg", "dmesg [lines]: the end of the kernel log", cmd_dmesg},
               {"irqs", "interrupt handlers and how often each ran", cmd_irqs},
               {"timers", "the clock, the beat, and who sleeps until when", cmd_timers},
               {"mem", "mem <address> <bytes>: physical or kernel virtual", cmd_mem},
               {"r", "r <address> [1|2|4|8]: reads one register", cmd_read},
               {"w", "w ! <address> <value> [1|2|4|8]: writes one", cmd_write}};
    for (uint32_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        (void)kdl_add_command(all[i].name, all[i].help, all[i].fn, NULL);
    }
    kdl_set_went_on(sched_machine_went_on);
}
