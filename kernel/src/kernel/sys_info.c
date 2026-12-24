/* What a program asks about the machine it is on and about itself:
 * `sysinfo`, `uname`, `getcpu`, the limits, CPU affinity, `membarrier`,
 * `personality` (plan B2.7). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "core/caps.h"
#include "core/cpumap.h"
#include "core/errno.h"
#include "core/utsname.h"
#include "kernel/filecache.h"
#include "kernel/abiput.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/swap.h"
#include "kernel/syscall.h"
#include "kernel/uspace.h"

/* ── the machine ────────────────────────────────────────────────────────── */

/* `struct sysinfo` on LP64. The load averages are left 0 and belong to
 * /proc/loadavg; there is no shared, buffer or high memory to report. */
#define SYSINFO_BYTES 112u
#define SYSINFO_UPTIME 0u
#define SYSINFO_TOTALRAM 32u
#define SYSINFO_FREERAM 40u
#define SYSINFO_BUFFERRAM 56u /* what the filesystem's cache holds, as Linux counts its buffers here */
#define SYSINFO_TOTALSWAP 64u
#define SYSINFO_FREESWAP 72u
#define SYSINFO_PROCS 80u
#define SYSINFO_MEM_UNIT 104u

static int64_t sys_sysinfo(struct trapframe *tf) {
    uint8_t out[SYSINFO_BYTES] = {0};
    uint32_t slots = 0, used = 0;
    uint64_t written = 0, read_back = 0, cached = 0, idle = 0;
    swap_report(&slots, &used, &written, &read_back);
    filecache_sizes(&cached, &idle);
    put_stat_u64(out, SYSINFO_BUFFERRAM, cached);
    put_stat_u64(out, SYSINFO_UPTIME, timer_ns() / 1000000000ull);
    put_stat_u64(out, SYSINFO_TOTALRAM, (uint64_t)mem_total_pages() * PAGE_SIZE);
    put_stat_u64(out, SYSINFO_FREERAM, (uint64_t)mem_free_pages_count() * PAGE_SIZE);
    put_stat_u64(out, SYSINFO_TOTALSWAP, (uint64_t)slots * PAGE_SIZE);
    put_stat_u64(out, SYSINFO_FREESWAP, (uint64_t)(slots - used) * PAGE_SIZE);
    put_stat_u32(out, SYSINFO_PROCS, sched_live_threads()); /* 16 bits, and at most 512 */
    put_stat_u32(out, SYSINFO_MEM_UNIT, 1u);
    return uspace_copy_out(sysarg(tf, 0), out, sizeof out) == KERR_OK ? 0 : KERR_FAULT;
}

/* uname(buf) — six 65-byte fields, in order.
 *
 * A Go program reads this during start-up on some paths, and a userland that
 * cannot say what it is running on has no way to report itself. The strings
 * are the ones this system actually is: a kernel that called itself Linux
 * here would be lying to anything that looked, and the Linux *ABI* is what
 * is shared, not the kernel. */
static int64_t sys_uname(struct trapframe *tf) {
    const char *const fields[6] = {"minikern", utsname_host(), utsname_release(), "QuokkaOS",
                                     "riscv64", ""};
    uint8_t out[6u * 65u] = {0};
    for (uint32_t f = 0; f < 6u; f++) {
        for (uint32_t i = 0; i < 64u && fields[f][i] != '\0'; i++) {
            out[f * 65u + i] = (uint8_t)fields[f][i];
        }
    }
    return uspace_copy_out(sysarg(tf, 0), out, sizeof out) == KERR_OK ? 0 : KERR_FAULT;
}

/* `getcpu(cpu, node, unused)`: either may be NULL. One node. */
static int64_t sys_getcpu(struct trapframe *tf) {
    uint64_t me = cpumap_cpus_of(1ull << smp_hart_index(), smp_running_mask());
    uint32_t cpu = me != 0 ? (uint32_t)__builtin_ctzll(me) : 0u, node = 0;
    if ((sysarg(tf, 0) != 0 && uspace_copy_out(sysarg(tf, 0), &cpu, sizeof cpu) != KERR_OK) ||
        (sysarg(tf, 1) != 0 && uspace_copy_out(sysarg(tf, 1), &node, sizeof node) != KERR_OK)) {
        return KERR_FAULT;
    }
    return 0;
}

/* `personality(persona)`: there is one, Linux's own (0). Asking which
 * (0xffffffff) and setting that one both work. */
static int64_t sys_personality(struct trapframe *tf) {
    uint32_t persona = (uint32_t)sysarg(tf, 0);
    return persona == 0 || persona == 0xffffffffu ? 0 : KERR_INVAL;
}

/* ── which harts ────────────────────────────────────────────────────────── */

/* `sched_getaffinity(pid, len, mask)`.
 *
 * Reports **this thread's** mask, which until affinity existed was "every
 * CPU the machine has" — true then and a lie afterwards. A runtime that sets
 * an affinity and reads it back has to see what it set, and one that reads
 * it without setting it has to see the harts it can actually be placed on:
 * a reserved hart is not available to it, however present it is. */
static int64_t sys_sched_getaffinity(struct trapframe *tf) {
    uint64_t bytes = sysarg(tf, 1), allowed = 0;
    if (bytes < sizeof allowed || bytes % sizeof allowed != 0) {
        return KERR_INVAL;
    }
    if (!sched_affinity_of(sysarg(tf, 0), &allowed)) {
        return KERR_SRCH;
    }
    allowed = cpumap_cpus_of(allowed, smp_running_mask());
    /* The result is how much was written; a libc clears the rest. */
    return uspace_copy_out(sysarg(tf, 2), &allowed, sizeof allowed) == KERR_OK
               ? (int64_t)sizeof allowed
               : KERR_FAULT;
}

/* `sched_setaffinity(pid, len, mask)`, for the caller or another thread of
 * its process; anyone else's would need a rule about who may. */
static int64_t sys_sched_setaffinity(struct trapframe *tf) {
    uint64_t tid = sysarg(tf, 0), bytes = sysarg(tf, 1), want = 0;
    const struct uproc *of = tid == 0 ? uspace_current() : sched_proc_of(tid);
    bytes = bytes > sizeof want ? sizeof want : bytes;
    if (uspace_copy_in(&want, sysarg(tf, 2), (uint32_t)bytes) != KERR_OK) {
        return KERR_FAULT;
    }
    if (of == NULL) {
        return KERR_SRCH;
    }
    if (of != uspace_current()) {
        return KERR_PERM;
    }
    return sched_set_affinity_of(tid, cpumap_harts_of(want, smp_running_mask())) ? 0 : KERR_INVAL;
}

/* ── limits ─────────────────────────────────────────────────────────────── */

/* Resource limits. A runtime reads the stack limit during initialisation to
 * decide how much of its own stack it may use, so an error here is not
 * ignorable — and a *small* answer would make it refuse to start threads.
 *
 * The honest numbers are this kernel's own: a thread's stack is what it was
 * given, and nothing here enforces a limit on anything, so every limit is
 * reported as unlimited except the stack, whose real value is known. */
#define RLIMIT_STACK 3u
#define RLIMIT_NPROC 6u
#define RLIMIT_NOFILE 7u
#define RLIM_INFINITY 0xFFFFFFFFFFFFFFFFull

struct user_rlimit {
    uint64_t soft;
    uint64_t hard;
};
#define RLIMIT_COUNT 16u
#define STACK_LIMIT ((uint64_t)USER_STACK_LIMIT_PAGES * PAGE_SIZE)

/* `prlimit64(pid, resource, new, old)`.
 *
 * This **answered and enforced nothing** until now: every limit read as
 * infinite except the stack, and setting one was refused. A stored limit
 * that nothing consults is worse than an absent one, because a program
 * reads it and plans around a number nothing will hold it to — so the two
 * that this kernel can actually enforce are enforced, and the rest still
 * read as infinite because that is the truth about them.
 *
 * The privilege rule is POSIX's and is the whole point of a hard limit: a
 * process may lower either, may raise its **soft** limit up to the hard
 * one, and may raise the **hard** limit only as root. Without that, a limit
 * is a suggestion a program can decline.
 */
static int64_t rlimit_get(struct uproc *me, uint64_t which, struct user_rlimit *out) {
    switch (which) {
    case RLIMIT_STACK:
        out->soft = me->rlim_stack_soft == 0 ? STACK_LIMIT : me->rlim_stack_soft;
        out->hard = me->rlim_stack_hard == 0 ? STACK_LIMIT : me->rlim_stack_hard;
        return 0;
    case RLIMIT_NOFILE:
        out->soft = me->rlim_nofile_soft == 0 ? FD_MAX : me->rlim_nofile_soft;
        out->hard = me->rlim_nofile_hard == 0 ? FD_MAX : me->rlim_nofile_hard;
        return 0;
    case RLIMIT_NPROC:
        out->soft = me->rlim_nproc_soft == 0 ? RLIM_INFINITY : me->rlim_nproc_soft;
        out->hard = me->rlim_nproc_hard == 0 ? RLIM_INFINITY : me->rlim_nproc_hard;
        return 0;
    default:
        out->soft = RLIM_INFINITY;
        out->hard = RLIM_INFINITY;
        return 0;
    }
}

static int64_t rlimit_set(struct uproc *me, uint64_t which, const struct user_rlimit *in) {
    uint64_t *soft, *hard;
    uint64_t ceiling;
    switch (which) {
    case RLIMIT_NOFILE:
        soft = &me->rlim_nofile_soft;
        hard = &me->rlim_nofile_hard;
        ceiling = FD_MAX;
        break;
    case RLIMIT_NPROC:
        soft = &me->rlim_nproc_soft;
        hard = &me->rlim_nproc_hard;
        ceiling = PROC_MAX;
        break;
    case RLIMIT_STACK: /* taken up by the next `execve`, as `record_stack` says */
        soft = &me->rlim_stack_soft;
        hard = &me->rlim_stack_hard;
        ceiling = STACK_LIMIT;
        break;
    default:
        /* Not storable here, and **refused rather than accepted and
         * dropped**: a caller that is told its limit was set and finds it
         * was not has been lied to. */
        return KERR_PERM;
    }
    if (in->soft > in->hard) {
        return KERR_INVAL;
    }
    {
        uint64_t current_hard = *hard == 0 ? ceiling : *hard;
        /* Raising the hard limit is root's alone. Lowering is anybody's,
         * and is one-way for the same reason dropping a uid is. */
        if (in->hard > current_hard && !uspace_capable(CAP_SYS_RESOURCE)) {
            return KERR_PERM;
        }
    }
    *soft = in->soft > ceiling ? ceiling : in->soft;
    *hard = in->hard > ceiling ? ceiling : in->hard;
    return 0;
}

/* Whose limits a call is about. Another process's take its owner, or
 * CAP_SYS_RESOURCE. */
static int limits_subject(uint32_t pid, struct uproc **out) {
    struct uproc *me = uspace_current();
    *out = pid == 0 ? me : uspace_by_pid(pid);
    if (*out == NULL) {
        return KERR_SRCH;
    }
    return (*out)->uid == me->uid || uspace_capable(CAP_SYS_RESOURCE) ? KERR_OK : KERR_PERM;
}

static int64_t sys_prlimit64(struct trapframe *tf) {
    uint64_t which = sysarg(tf, 1);
    virt_t in = sysarg(tf, 2), out = sysarg(tf, 3);
    struct user_rlimit old = {0}, want = {0};
    struct uproc *p = NULL;
    int rc = which >= RLIMIT_COUNT ? KERR_INVAL : limits_subject((uint32_t)sysarg(tf, 0), &p);
    if (rc != KERR_OK) {
        return rc;
    }
    if (in != 0 && uspace_copy_in(&want, in, sizeof want) != KERR_OK) {
        return KERR_FAULT;
    }
    /* **Read before write**, so a caller doing both in one call sees the old
     * values: the save-and-restore idiom. */
    (void)rlimit_get(p, which, &old);
    if (in != 0 && !(want.soft == old.soft && want.hard == old.hard)) {
        rc = (int)rlimit_set(p, which, &want);
    }
    if (rc == KERR_OK && out != 0 && uspace_copy_out(out, &old, sizeof old) != KERR_OK) {
        return KERR_FAULT;
    }
    return rc;
}

/* ── membarrier ─────────────────────────────────────────────────────────── */

/* A barrier on every hart this process may be running on, for code that
 * keeps its fast path free of one: musl's loader uses it when a library
 * brings thread-local storage, a JIT to publish code. Both kinds are done by
 * the same trip round the harts, whose firmware half orders memory and
 * refetches instructions. The private forms must be registered for first, as
 * on Linux. */
#define MEMBARRIER_QUERY 0u
#define MEMBARRIER_GLOBAL (1u << 0)
#define MEMBARRIER_PRIVATE (1u << 3)
#define MEMBARRIER_REGISTER_PRIVATE (1u << 4)
#define MEMBARRIER_PRIVATE_CORE (1u << 5)
#define MEMBARRIER_REGISTER_PRIVATE_CORE (1u << 6)

static int64_t sys_membarrier(struct trapframe *tf) {
    struct uproc *me = uspace_current();
    uint32_t command = (uint32_t)sysarg(tf, 0);
    if (sysarg(tf, 1) != 0) {
        return KERR_INVAL;
    }
    switch (command) {
    case MEMBARRIER_QUERY:
        return MEMBARRIER_GLOBAL | MEMBARRIER_PRIVATE | MEMBARRIER_REGISTER_PRIVATE |
               MEMBARRIER_PRIVATE_CORE | MEMBARRIER_REGISTER_PRIVATE_CORE;
    case MEMBARRIER_REGISTER_PRIVATE:
    case MEMBARRIER_REGISTER_PRIVATE_CORE:
        me->membarriers |= command >> 1; /* the command it allows is the bit below */
        return 0;
    case MEMBARRIER_PRIVATE:
    case MEMBARRIER_PRIVATE_CORE:
        if ((me->membarriers & command) == 0) {
            return KERR_PERM;
        }
        mmu_sync_code_everywhere();
        return 0;
    case MEMBARRIER_GLOBAL:
        mmu_sync_code_everywhere();
        return 0;
    default:
        return KERR_INVAL;
    }
}

const struct syscall_entry sys_info_table[] = {
    {SYS_SCHED_GETAFFINITY, "sched_getaffinity", sys_sched_getaffinity},
    {SYS_SCHED_SETAFFINITY, "sched_setaffinity", sys_sched_setaffinity},
    {SYS_PRLIMIT64, "prlimit64", sys_prlimit64},
    {160u, "uname", sys_uname},
    {92u, "personality", sys_personality},
    {168u, "getcpu", sys_getcpu},
    {179u, "sysinfo", sys_sysinfo},
    {283u, "membarrier", sys_membarrier},
    {0, NULL, NULL},
};
