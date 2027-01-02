#include "kernel/areafile.h"
#include "kernel/abiput.h"
#include "kernel/pollwait.h"
#include "kernel/filepages.h"
#include "core/pagecache.h"
#include "kernel/shmem.h"
#include "kernel/syscall.h"

#include "kernel/fschange.h"
#include "kernel/kcost.h"
#include "kernel/mem.h"
#include "kernel/memfd.h"

#include "core/pathres.h"
#include "kernel/perm.h"
#include "core/vfs.h"
#include "kernel/procfs.h"
#include "kernel/wallclock.h"
#include "kernel/xfsmount.h"

#include "kernel/klock.h"

/* `setpriority`'s first argument. Only the process one is meaningful here:
 * there are no process groups and one user. */

/* The scheduling policies, as user space numbers them. */

#include <stddef.h>

#include "core/console.h"
#include "core/elf.h"
#include "core/errno.h"
#include "kernel/random.h"
#include "kernel/fdobjects.h"
#include "kernel/flock.h"
#include "core/reclock.h"
#include "core/spacelog.h"
#include "core/utsname.h"
#include "kernel/file.h"
#include "kernel/sched.h"
#include "kernel/swap.h"
#include "kernel/signal.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/sbi.h"
#include "arch/riscv/mmu.h"
#include "arch/riscv/sigframe.h"
#include "arch/riscv/timer.h"
#include "kernel/slowopen.h"
#include "lib/kfmt.h"
#include "kernel/uspace.h"
#include "kernel/volumes.h"

/* **A user pointer is acceptable only if the process has it mapped.**
 *
 * Every check in this file used to be `p == 0 || p >= USER_TOP`, and on this
 * kernel that is not a check at all: `USER_TOP` is 0x4000000000 and the
 * kernel is **identity-mapped in the bottom half**, at 0x80200000 — far
 * below it. So the kernel's own addresses are "valid user addresses" by that
 * test, and a program could hand one to any syscall.
 *
 * The Rule 25 suite found two of them on its first run: `write` printed the
 * kernel's own text to the console, and `clock_gettime` wrote a timespec
 * into it. The first is kernel memory disclosure and the second is arbitrary
 * kernel memory corruption, both from an unprivileged program, and both
 * needed one line to ask for.
 *
 * `uspace_can_read` and `uspace_can_write` were already here and already
 * right: they walk the *calling process's* page tables and require `PTE_U`,
 * which the kernel's mapping does not have. One syscall was using them —
 * `sched_setaffinity`, written days ago — which is why it was the one case
 * the suite found already closed.
 *
 * `CLAUDE.md` lists the bottom-half mapping as a known cost, and records
 * that the workaround had "already cost one memory-corruption bug". This is
 * the second and third, and the lesson is narrower than the layout: a bounds
 * check against a constant is not a permission check, and only the page
 * tables know what a process may touch. */
static bool may_read(const volatile void *p, uint64_t n) {
    return uspace_can_read((virt_t)(uintptr_t)p, (uint32_t)n);
}

static bool may_write(const volatile void *p, uint64_t n) {
    return uspace_can_write((virt_t)(uintptr_t)p, (uint32_t)n);
}

static uint64_t calls;
static uint32_t trace_budget;

static uint32_t trace_pid; /* 0: every process's calls count */

void syscall_set_trace(uint32_t budget) {
    trace_budget = budget;
}

void syscall_set_trace_pid(uint32_t pid) {
    trace_pid = pid;
}

/* Whether this call is one the trace budget is spent on. */
static bool traced(void) {
    const struct uproc *me;
    if (trace_budget == 0) {
        return false;
    }
    me = trace_pid != 0 ? uspace_current() : NULL;
    return trace_pid == 0 || (me != NULL && me->pid == trace_pid);
}

/* The three calls a runtime sleeps in, logged with the duration they asked
 * for when tracing. The arguments are pointers, so the ordinary trace shows
 * an address where the interesting number is a length of time — and a sleep
 * that takes twenty times longer than asked is invisible without it. Its own
 * switch rather than the general trace's budget, because a sleep happens
 * after hundreds of other calls and a budget is long gone by then. */
static bool tracing_sleeps;
static bool tracing_errors;

bool syscall_tracing_calls(void) {
    return trace_budget != 0 || tracing_errors;
}
static bool tracing_errors_briefly; /* without the failures every program expects, and one line a call */

/* Logs every call that **fails**, rather than the first N calls of any kind.
 *
 * A budget is useless for anything that happens late: a child process makes
 * its first call thousands of calls into the program's life, and by then the
 * budget is long gone. Failures are rare and are what a diagnosis needs —
 * this is how the one failing syscall in a child's setup was found, where
 * the child's only visible symptom was the exit status a runtime uses for
 * "the child could not start". */
void syscall_trace_errors(bool on) {
    tracing_errors = on;
    tracing_errors_briefly = false;
}

void syscall_trace_errors_briefly(void) {
    tracing_errors = true;
    tracing_errors_briefly = true;
}

#define NR_MREMAP 216u

/* Failures that are how a program is meant to be answered, left out of the
 * brief trace: "not now" and "time is up" (every poll and timed wait), an
 * interrupted call, and the mremap that cannot grow in place, by which
 * musl's pthread_getattr_np measures the main thread's stack a page at a
 * time (two thousand refusals a look, each a console line). */
static bool expected_failure(uint64_t nr, int64_t result) {
    return result == KERR_AGAIN || result == KERR_TIMEDOUT || result == KERR_INTR ||
           (nr == NR_MREMAP && result == KERR_NOMEM);
}

void syscall_trace_sleeps(bool on) {
    tracing_sleeps = on;
}

bool syscall_tracing_sleeps(void) {
    return tracing_sleeps;
}

bool syscall_tracing_errors(void) {
    return tracing_errors;
}

void syscall_trace_sleep(const char *what, uint64_t ns) {
    if (!tracing_sleeps) {
        return;
    }
    kprintf("sleep: %s for %llu us\n", what, (unsigned long long)(ns / 1000u));
}

static uint64_t refused;

/* Which numbers have already been complained about, so that a runtime
 * polling an unimplemented call does not bury the log. 512 bits covers the
 * whole generic table. */
static uint64_t complained[8];

/* The flags `mmap` is called with, and **what each one actually gets**.
 *
 * This used to be three constants and a sentence saying the rest were
 * "accepted and ignored because they are advisory on Linux too", which was
 * true of some of them and a quiet lie about the others. A flag this kernel
 * accepts and does not deliver leaves the caller's assumption standing,
 * which is the failure this project keeps paying for — so each one now has
 * one of three answers, written down where it can be checked:
 *
 *   - **honoured**: it changes what happens here.
 *   - **vacuous**: it asks for something that is already true. `MAP_NORESERVE`
 *     asks for memory not to be committed up front, and since demand paging
 *     that is what every mapping does; there is no swap, so `MAP_LOCKED`'s
 *     pages cannot be evicted either. Saying so is not the same as ignoring
 *     it, and writing it down is what stops someone "implementing" it.
 *   - **refused**: it would otherwise be accepted and not delivered.
 *     `MAP_SHARED` is honoured for anonymous memory (`kernel/shmem.h`) and
 *     for a device that maps its own frames (`file_ops.map_page`); of a
 *     regular file it would be a private mapping that two processes each
 *     believe the other can see — writes that silently go nowhere — so
 *     there it is refused. `MAP_GROWSDOWN` would promise a mapping that grows
 *     downwards, and nothing here grows one. `MAP_HUGETLB` was in this list
 *     until there were huge pages to give, which is the right place for a
 *     flag to wait.
 */
#define MAP_SHARED 0x000001u
#define MAP_PRIVATE 0x000002u
#define MAP_FIXED 0x000010u
#define MAP_ANONYMOUS 0x000020u
#define MAP_GROWSDOWN 0x000100u
#define MAP_DENYWRITE 0x000800u
#define MAP_EXECUTABLE 0x001000u
#define MAP_LOCKED 0x002000u
#define MAP_NORESERVE 0x004000u
#define MAP_POPULATE 0x008000u
#define MAP_NONBLOCK 0x010000u
#define MAP_STACK 0x020000u
#define MAP_HUGETLB 0x040000u /* honoured: 2 MiB pages, one entry each */
#define MAP_FIXED_NOREPLACE 0x100000u

/* A flag the kernel will not deliver, and its name — because `EINVAL` tells
 * a program nothing, and the kernel's log is the only place the reason can
 * appear. */
struct refused_map_flag {
    uint64_t bit;
    const char *name;
};

static const struct refused_map_flag refused_map_flags[] = {
    {MAP_GROWSDOWN, "MAP_GROWSDOWN"},
};

/* The `MAP_SHARED` request there are no shared frames for, named for the
 * log like the refused flags. Its bit is above every real flag's: it only
 * marks "already said" in `complained_flags`. */
static const struct refused_map_flag shared_unmappable = {
    1ull << 41, "MAP_SHARED of a file with no frames to share"};

/* The flags `mremap` is called with. `MREMAP_FIXED` is the only one that
 * reads the fifth argument, which is why the argument is not read without
 * it: the register holds whatever the caller left there. */
/* `madvise`'s advice, of which this kernel acts on one. */
#define MADV_PAGEOUT 21u

#define MREMAP_MAYMOVE 0x01u
#define MREMAP_FIXED 0x02u
#define MREMAP_DONTUNMAP 0x04u

/* The clocks `clock_gettime` knows. Both come from the same tick here: this
 * kernel has no wall clock, and inventing one would be worse than a
 * monotonic count that is honest about what it is. */
#define CLOCK_REALTIME 0u
#define CLOCK_MONOTONIC 1u

/* A `struct timespec` as user space sees it: two 64-bit words, which is one
 * shape here where the 32-bit architecture had a `timespec` and a
 * `__kernel_timespec` and syscalls taking each. */
struct user_timespec {
    int64_t sec;
    int64_t nsec;
};

/* One entry of an `iovec` array, for `writev`. */
struct user_iovec {
    uint64_t base;
    uint64_t len;
};

/* The low byte, as Linux keeps it: `exit(-1)` is status 255. A negative
 * status is how a death by signal is recorded (`uspace_exit(-signo)`), and a
 * program's own exit must never read as one. */

static int64_t sys_exit(struct trapframe *tf) {
    uspace_exit((int64_t)(sysarg(tf, 0) & SYSCALL_EXIT_CODE_MASK));
    return 0; /* not reached */
}

static int64_t sys_brk(struct trapframe *tf) {
    return (int64_t)uspace_brk(uspace_current(), sysarg(tf, 0));
}

/* Which flags have already been complained about, so that a program looping
 * on a refused mapping does not bury the log — the same reason the
 * unimplemented syscalls have `complained` above. */
static uint64_t complained_flags;

/* The first flag in this request that the kernel will not deliver, or NULL. */
static const struct refused_map_flag *refused_flag(uint64_t flags) {
    for (uint32_t i = 0; i < sizeof refused_map_flags / sizeof refused_map_flags[0]; i++) {
        if ((flags & refused_map_flags[i].bit) != 0) {
            return &refused_map_flags[i];
        }
    }
    return NULL;
}

/* Attaches a file to a mapping request.
 *
 * **The mapping takes its own reference**, which is what makes `mmap` of a
 * file independent of the descriptor: a program that maps a file and closes
 * the descriptor keeps its mapping, and that is not a courtesy — it is the
 * ordinary way the call is used.
 *
 * The offset must be page aligned, because a mapping starts at a page.
 * The mapping **may** reach past the file's end: a loader maps a library's
 * whole span from its file and lays the rest over it afterwards. Touching a
 * page that is wholly past the end is `SIGBUS` (`back_for_region`). */
static int file_backing(struct uspace_mapping *m, int32_t fd, uint64_t offset) {
    const struct file *f = fd_get(fd);
    int rc;
    if (f != NULL && f->ops->map_area != NULL) {
        return KERR_INVAL; /* a device's memory is shared or not mapped at all, as on Linux */
    }
    if ((offset & (PAGE_SIZE - 1u)) != 0) {
        return KERR_INVAL;
    }
    if (offset + m->bytes < offset) {
        return KERR_OVERFLOW;
    }
    rc = fdobjects_mapped_file(fd, &m->file);
    m->offset = offset;
    m->huge = false; /* a file is read in 4 KiB pages, so it is mapped in them */
    return rc;
}

#define MAP_PROT_READ 0x1u
#define MAP_PROT_WRITE 0x2u
#define MAP_PROT_EXEC 0x4u

/* W^X (ROADMAP §6): a user mapping is never writable and executable at
 * once. A page an attacker can both write and run turns a memory-corruption
 * bug into code execution in one step, so `mmap` and `mprotect` refuse it
 * with `EACCES` — what Linux answers under SELinux's `execmem` denial. The
 * JIT's way, writing a page and then making it read-and-execute, still
 * works. `minikern.allowwx` turns the refusal off: the control. */
static bool allow_write_and_execute;

void syscall_allow_write_and_execute(bool on) {
    allow_write_and_execute = on;
}

static bool writable_and_executable(uint32_t prot) {
    uint32_t both = MAP_PROT_WRITE | MAP_PROT_EXEC;
    return !allow_write_and_execute && (prot & both) == both;
}

/* Whether the descriptor's mode allows the rights a shared mapping asks for:
 * Linux's `EACCES` — reading needs a readable descriptor, and a shared
 * write needs a writable one, because the stores reach the device. */
static bool open_mode_allows(const struct file *f, uint32_t prot) {
    uint32_t mode = f->flags & O_ACCMODE;
    return !((prot & MAP_PROT_READ) != 0 && mode == O_WRONLY) &&
           !((prot & MAP_PROT_WRITE) != 0 && mode == O_RDONLY);
}

/* An area (kernel/areafile.h) for a `MAP_SHARED` request: a mapping holds it
 * itself, so the descriptor may close and the driver delete it. */
static int area_backing(struct uspace_mapping *m, struct area *a, uint64_t span, uint64_t inside) {
    uint64_t bytes = (uint64_t)a->pages * PAGE_SIZE;
    int rc;
    if ((m->prot & MAP_PROT_EXEC) != 0) {
        return KERR_ACCES;
    }
    if (inside >= bytes || span > bytes - inside) {
        return KERR_INVAL;
    }
    rc = areafile_new(a, &m->file);
    m->offset = inside;
    m->shared = rc == KERR_OK;
    m->huge = false;
    return rc;
}

/* A device's own frames. The last page is asked for now, so that a mapping
 * past the device's end is refused here and not at a fault later. */
static int frames_backing(struct uspace_mapping *m, struct file *f, uint64_t offset, uint64_t span) {
    phys_t last = 0;
    if (f->ops->map_page == NULL ||
        f->ops->map_page(f, offset + span - PAGE_SIZE, &last) != KERR_OK) {
        return KERR_INVAL;
    }
    m->file = file_get(f);
    m->offset = offset;
    m->shared = true;
    m->huge = false; /* one page at a time */
    m->no_write = (f->flags & O_ACCMODE) == O_RDONLY; /* mprotect may not add what the descriptor could not give */
    return KERR_OK;
}

/* Attaches a device's own frames to a `MAP_SHARED` request.
 *
 * The device answers for every page: the last one is asked for here, so a
 * mapping that would reach past the device is refused at `mmap` rather than
 * faulting later on a page nobody can back. KERR_NODEV when the object has
 * no frames to share (`refused` says so in the log). */
static int shared_backing(struct uspace_mapping *m, int32_t fd, uint64_t offset) {
    struct file *f = fd_use(fd);
    uint64_t span = (m->bytes + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u);
    uint64_t inside = 0;
    struct area *a;
    if (f == NULL) {
        return KERR_BADF;
    }
    if (f->ops->map_page == NULL && f->ops->map_area == NULL) {
        return KERR_NODEV;
    }
    if ((offset & (PAGE_SIZE - 1u)) != 0 || span == 0 || offset + span < offset) {
        return KERR_INVAL;
    }
    if (!open_mode_allows(f, m->prot)) {
        return KERR_ACCES;
    }
    a = f->ops->map_area == NULL ? NULL : f->ops->map_area(f, offset, &inside);
    return a != NULL ? area_backing(m, a, span, inside) : frames_backing(m, f, offset, span);
}

/* Whether a `MAP_SHARED` request of a file with no frames of its own (one on
 * disk) can be served as a private mapping that no one can tell apart: it asks
 * for no write, and its descriptor was opened read-only, so nothing can ever
 * write through it (VMA_NOWRITE keeps `mprotect` from changing that).
 * xkbcommon and fontconfig map their files so. A shared mapping that could be
 * written stays refused (ENODEV): there is no page cache to share. */
static bool read_only_view(const struct uspace_mapping *m, int32_t fd) {
    const struct file *f = fd_get(fd);
    return f != NULL && (m->prot & MAP_PROT_WRITE) == 0 && (f->flags & O_ACCMODE) == O_RDONLY;
}

/* A `MAP_SHARED` request of a file on disk: the file's pages in the cache
 * (kernel/filepages.h), when the descriptor can write or somebody already
 * maps the file to store into. A read-only descriptor of a file nobody
 * stores into keeps the private view below. KERR_NODEV for anything that is
 * not such a file. */
static int shared_file_backing(struct uspace_mapping *m, int32_t fd, uint64_t offset) {
    const struct file *f = fd_get(fd);
    struct pagecache_file *pages = fdobjects_pages_of(fd);
    uint64_t span = (m->bytes + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u);
    bool writer = f != NULL && (f->flags & O_ACCMODE) == O_RDWR;
    int rc;
    if (f == NULL || pages == NULL || (!writer && pages->storers == 0)) {
        return KERR_NODEV;
    }
    if ((m->prot & MAP_PROT_EXEC) != 0 || !open_mode_allows(f, m->prot)) {
        return KERR_ACCES;
    }
    if ((offset & (PAGE_SIZE - 1u)) != 0 || span == 0 || offset + span < offset) {
        return KERR_INVAL;
    }
    rc = filepages_map(pages, offset, span, writer, &m->file);
    m->offset = offset;
    m->shared = rc == KERR_OK;
    m->huge = false;
    m->no_write = !writer; /* mprotect may not add what the descriptor could not give */
    return rc;
}

/* Says once why a request was refused — the reason `EINVAL` cannot carry. */
static void refuse_mapping_once(const struct refused_map_flag *no) {
    if ((complained_flags & no->bit) == 0) {
        complained_flags |= no->bit;
        kprintf("mmap: %s refused — it would be accepted and not delivered\n", no->name);
    }
}

/* What backs a mapping request: nothing, a file read privately, or a
 * device's frames shared. */
static int backing_for(struct uspace_mapping *m, uint64_t flags, int32_t fd, uint64_t offset) {
    int rc;
    if ((flags & (MAP_SHARED | MAP_PRIVATE)) == 0 || m->bytes == 0) {
        return KERR_INVAL;
    }
    if ((flags & MAP_SHARED) == 0) {
        return (flags & MAP_ANONYMOUS) != 0 ? KERR_OK : file_backing(m, fd, offset);
    }
    if ((flags & MAP_ANONYMOUS) != 0) {
        m->shared = true;
        m->huge = false; /* the object's frames, one page at a time */
        return shmem_new(m->bytes, &m->file);
    }
    rc = shared_backing(m, fd, offset);
    rc = rc == KERR_NODEV ? shared_file_backing(m, fd, offset) : rc;
    if (rc == KERR_NODEV && read_only_view(m, fd)) {
        rc = file_backing(m, fd, offset); /* the read-only file's bytes, read privately: nothing can tell */
        m->no_write = rc == KERR_OK;
    } else if (rc == KERR_NODEV) {
        refuse_mapping_once(&shared_unmappable);
    }
    return rc;
}

static int64_t sys_mmap(struct trapframe *tf) {
    uint64_t flags = sysarg(tf, 3);
    const struct refused_map_flag *no = refused_flag(flags);
    /* **Zeroed, not merely filled in.** Every field it does not set has to
     * mean "not asked for", and the one that bites is the file: a mapping
     * request with a stack-garbage file pointer would have the record
     * believing an anonymous mapping was backed by something. */
    struct uspace_mapping m = {0};
    virt_t out = 0;
    int rc;
    if (no != NULL) {
        refuse_mapping_once(no);
        return KERR_INVAL;
    }
    if (writable_and_executable((uint32_t)sysarg(tf, 2))) {
        return KERR_ACCES;
    }
    m.at = sysarg(tf, 0);
    m.bytes = sysarg(tf, 1);
    m.prot = (uint32_t)sysarg(tf, 2);
    /* `MAP_FIXED_NOREPLACE` is the same insistence on an address as
     * `MAP_FIXED`, with the opposite answer to a collision — and it is its
     * own bit, not an addition to `MAP_FIXED`. `MAP_LOCKED` populates
     * because that is what locking does on Linux, and a locked mapping
     * whose pages arrived later would not have been locked. */
    m.fixed = (flags & (MAP_FIXED | MAP_FIXED_NOREPLACE)) != 0;
    m.noreplace = (flags & MAP_FIXED_NOREPLACE) != 0;
    m.populate = (flags & (MAP_POPULATE | MAP_LOCKED)) != 0;
    /* `MAP_HUGETLB` was **refused** until there were huge pages to give,
     * because 4 KiB pages behind that flag break the one assumption that is
     * the reason to ask for it. It is honoured now: the mapping is placed on
     * a 2 MiB boundary and each block is backed as a single entry. A block
     * that cannot be had contiguously falls back to 4 KiB pages rather than
     * failing the mapping — `uspace_huge_pages` says how many were real. */
    m.huge = (flags & MAP_HUGETLB) != 0;
    rc = backing_for(&m, flags, (int32_t)sysarg(tf, 4), sysarg(tf, 5));
    if (rc != KERR_OK) {
        return rc;
    }
    rc = uspace_map(uspace_current(), &m, &out);
    if (rc != KERR_OK && m.file != NULL) {
        file_put(m.file); /* the mapping was refused, so its reference is not owed */
    }
    return rc == KERR_OK ? (int64_t)out : rc;
}

static int64_t sys_munmap(struct trapframe *tf) {
    return uspace_unmap(uspace_current(), sysarg(tf, 0), sysarg(tf, 1));
}

/* `mremap(old, old_size, new_size, flags, new_address)`.
 *
 * `MREMAP_DONTUNMAP` is **refused** rather than approximated: it asks for
 * the mapping to move and the old range to stay mapped and empty, so a
 * program can watch it being touched again. Treating it as an ordinary move
 * would leave such a program faulting on addresses it was promised, and a
 * flag honoured in name only is worse than one that is not there. */
/* `madvise`, of which one piece of advice now does something.
 *
 * **`MADV_PAGEOUT` is the program saying "I will not need these soon".**
 * Linux has exactly this advice for exactly this purpose, so a program
 * asking for it is asking an ordinary question — and it is the only way to
 * exercise swap on a machine with 8 GiB of memory, where the pressure that
 * would otherwise cause paging is unreachable.
 *
 * Everything else is still accepted and ignored, which for the rest of the
 * advice is honest: `MADV_DONTNEED` and `MADV_FREE` permit the kernel to
 * discard pages and this one keeps them, which is allowed and is what a
 * runtime copes with. Advice is advice; the only thing a kernel may not do
 * is *claim* to have taken it. */
/* `madvise(0, 0, MADV_AUDIT)` — **the audit, asked for by the program that
 * noticed something wrong.**
 *
 * The corruption is transient and the kernel cannot see it: by the time any
 * periodic check runs, the memory reads correctly again. The program is the
 * only thing that knows the moment, so it is given a way to say "now" — and
 * the number is a private one far outside the advice Linux defines, because
 * a program on a real kernel must get `EINVAL` for it rather than a
 * surprise.
 *
 * It is a debugging interface and it is only honoured under
 * `minikern.paranoid`, which is also what makes the audit affordable. */
/* Whether the kernel goes back to keeping the pages a program said it did
 * not need — the behaviour that caused §0's corruption.
 *
 * It stays, as a knob, for one reason: a test of the guarantee is only a
 * test if it fails when the guarantee is broken, and `minikern.keepadvice`
 * is how that is shown rather than asserted. `minikern.dontneed` exits 0
 * with it off and **193** with it on, which is the difference between a
 * regression test and a line of hopeful assembly. */
static bool keep_discarded_pages;

void syscall_keep_discarded_pages(bool on) {
    keep_discarded_pages = on;
}

#define MADV_DONTNEED 4u
#define MADV_FREE 8u
#define MADV_AUDIT 0x4d494eu

/* The advice that is right to accept and do nothing about: it promises the
 * program nothing (NORMAL, RANDOM, SEQUENTIAL, WILLNEED, MERGEABLE, huge page
 * hints, DUMP, COLD, COLLAPSE), or names what happens anyway (DOFORK,
 * KEEPONFORK). The rest changes what memory holds or who gets it and is not
 * built: `EINVAL`, as a Linux without it answers. */
#define MADV_HARMLESS                                                                           \
    (1u << 0 | 1u << 1 | 1u << 2 | 1u << 3 | 1u << 11 | 1u << 12 | 1u << 13 | 1u << 14 |        \
     1u << 15 | 1u << 16 | 1u << 17 | 1u << 19 | 1u << 20 | 1u << 25)

/* Whether advice, about memory at `at`, is a request Linux takes. */
static bool advice_is_valid(uint32_t advice, uint64_t at) {
    uint32_t known = MADV_HARMLESS | 1u << MADV_DONTNEED | 1u << MADV_FREE | 1u << MADV_PAGEOUT;
    return advice < 32u && (known >> advice & 1u) != 0 && (at & (PAGE_SIZE - 1u)) == 0;
}

#define MS_ASYNC 1u
#define MS_INVALIDATE 2u
#define MS_SYNC 4u

/* msync(addr, length, flags): what the range's shared file mappings hold is
 * written to their files (kernel/filepages.h); other mappings have nothing
 * to write. MS_ASYNC writes too: there is no later to leave it to. ENOMEM
 * when part of the range is not mapped, as Linux. */
static int64_t sys_msync(struct trapframe *tf) {
    virt_t at = sysarg(tf, 0), end = at + ((sysarg(tf, 1) + PAGE_SIZE - 1u) & ~(uint64_t)(PAGE_SIZE - 1u));
    uint32_t flags = (uint32_t)sysarg(tf, 2);
    int rc = KERR_OK;
    if ((at & (PAGE_SIZE - 1u)) != 0 || end < at || (flags & ~(MS_ASYNC | MS_INVALIDATE | MS_SYNC)) != 0 ||
        (flags & (MS_ASYNC | MS_SYNC)) == (MS_ASYNC | MS_SYNC)) {
        return KERR_INVAL;
    }
    while (rc == KERR_OK && at < end) {
        virt_t region_end = 0;
        struct file *f = uspace_shared_file_at(at, &region_end);
        if (f == NULL && !uspace_is_mapped_at(at)) {
            return KERR_NOMEM;
        }
        if (f != NULL) {
            (void)file_get(f); /* the write sleeps, and another thread may unmap meanwhile */
            rc = filepages_msync(f);
            file_put(f);
        }
        at = uspace_is_mapped_at(at) && region_end > at ? region_end : at + PAGE_SIZE;
    }
    return rc;
}

static int64_t sys_madvise(struct trapframe *tf) {
    uint64_t at = sysarg(tf, 0);
    uint64_t bytes = sysarg(tf, 1);
    uint32_t advice = (uint32_t)sysarg(tf, 2);
    uint64_t pages = (bytes + PAGE_SIZE - 1u) / PAGE_SIZE;
    if (advice == MADV_AUDIT) {
        if (at != 0) {
            uspace_audit_address(uspace_current(), at);
        } else {
            uspace_audit_aliases(uspace_current());
        }
        return 0;
    }
    if (!advice_is_valid(advice, at)) {
        return KERR_INVAL;
    }
    /* **`MADV_DONTNEED` and `MADV_FREE` are honoured, and have to be.**
     *
     * Their name says advice and their contract does not: for private
     * memory Linux guarantees the pages are gone and that the next read of
     * those addresses returns zero. A runtime builds on it — Go's allocator
     * returns memory this way, records the range as zeroed, and **skips
     * zeroing it** when it hands it out again. Keeping the pages therefore
     * does not mean "ignoring optional advice", it means telling the
     * program its memory is zero when it is full of the last owner's bytes,
     * which is where §0's corruption came from.
     *
     * `MADV_FREE` is the lazy form — the kernel may keep the pages until it
     * needs them, and a write cancels the discard. Discarding at once is a
     * correct implementation of it and a simpler one; what it costs is a
     * fault on the next touch, which is exactly what `MADV_DONTNEED` costs
     * and what the caller has already decided it can afford. */
    if ((advice == MADV_DONTNEED || advice == MADV_FREE) && !keep_discarded_pages) {
        return uspace_discard_range(uspace_current(), at, bytes) == KERR_OK ? 0 : KERR_INVAL;
    }
    if (advice != MADV_PAGEOUT) {
        return 0;
    }
    if ((at & (PAGE_SIZE - 1u)) != 0 || pages == 0 || pages > SWAP_MAX_SLOTS) {
        return KERR_INVAL;
    }
    /* The count of pages that actually went is not reported: `madvise`
     * answers 0 for success, and a program that could see how much was
     * paged out would be reading the kernel's memory pressure through a
     * call that promises nothing. The kernel's own counters say. */
    (void)uspace_reclaim_range(uspace_current(), at, pages);
    return 0;
}

static int64_t sys_mremap(struct trapframe *tf) {
    uint64_t flags = sysarg(tf, 3);
    virt_t to = (flags & MREMAP_FIXED) != 0 ? sysarg(tf, 4) : 0;
    virt_t out = 0;
    int rc;
    if ((flags & MREMAP_DONTUNMAP) != 0) {
        return KERR_INVAL;
    }
    if ((flags & MREMAP_FIXED) != 0 && (flags & MREMAP_MAYMOVE) == 0) {
        return KERR_INVAL; /* a destination the caller will not let it move to */
    }
    rc = uspace_remap(uspace_current(), sysarg(tf, 0), sysarg(tf, 1), sysarg(tf, 2),
                      (flags & MREMAP_MAYMOVE) != 0, to, &out);
    return rc == KERR_OK ? (int64_t)out : rc;
}

static int64_t sys_mprotect(struct trapframe *tf) {
    if (writable_and_executable((uint32_t)sysarg(tf, 2))) {
        return KERR_ACCES;
    }
    return uspace_protect(uspace_current(), sysarg(tf, 0), sysarg(tf, 1), (uint32_t)sysarg(tf, 2));
}

/* `riscv_flush_icache(start, end, flags)`: what `__clear_cache` calls after
 * writing code. Every hart, whatever was asked: the cheaper "only this
 * thread" needs it repeated when the thread moves. */
static int64_t sys_riscv_flush_icache(struct trapframe *tf) {
    if ((sysarg(tf, 2) & ~1ull) != 0) {
        return KERR_INVAL;
    }
    mmu_sync_code_everywhere();
    return 0;
}

/* The calls whose honest answer is "yes, fine".
 *
 * A runtime asks a lot of questions whose answers do not matter to a kernel
 * with one process and no signals: block this signal, set that alternate
 * stack, advise me about this memory, name this thread. Returning success
 * is correct — the thing asked for either happened trivially or has no
 * effect that can be observed yet. Returning an error instead is what makes
 * a runtime abort during initialisation. */
static int64_t sys_ok(struct trapframe *tf) {
    (void)tf;
    return 0;
}

/* splice(2) and tee(2): no descriptor here can be spliced, and Linux's own
 * answer for such a pair is EINVAL ("a descriptor does not support
 * splicing"), never ENOSYS. The difference decides whether a program works:
 * Go's io.Copy between two TCP connections tries splice first and falls
 * back to a read/write copy only on EINVAL — any other error ends the copy.
 * With ENOSYS every such copy moved 0 bytes and an echo server echoed
 * nothing (2026-12-16, found by test/hil/stress.py's echostress). */
static int64_t sys_splice_unsupported(struct trapframe *tf) {
    (void)tf;
    return KERR_INVAL;
}

/* The one process. A real `getpid` needs a process table; until there is
 * one, 1 is both true and useful — it is what an init process is. */
/* The calling process's own pid.
 *
 * **This returned the constant 1.** It was written when there was one
 * process and never revisited, and it is the quietest kind of wrong answer:
 * every process believed it was pid 1, so anything comparing pids compared
 * two 1s and agreed. It was found by running the process-group test as the
 * *third* program in a boot rather than the first — `getpgid(0)` gave the
 * real group and `getpid()` gave 1, and the test that had passed only
 * because both numbers happened to be 1 failed honestly. */
static int64_t sys_getpid(struct trapframe *tf) {
    struct uproc *me = uspace_current();
    (void)tf;
    return me != NULL ? (int64_t)uspace_pid_of(me) : 1;
}

/* The calling **thread's** id, which is a different number.
 *
 * It was aliased to `getpid` above, so every thread of a process reported
 * the same id — and a Go runtime records this as its thread's identity and
 * then preempts a goroutine with `tgkill(pid, that id, SIGURG)`. Since
 * `tgkill` resolves by thread id, every preemption signal was delivered to
 * whichever thread happened to be numbered 1: the right signal, to the
 * wrong thread. */
static bool one_tid;

void syscall_one_tid(bool on) {
    one_tid = on;
}

int64_t syscall_current_tid(void) {
    /* **A lever that puts the defect back**, because the only way to find
     * out what a wrong answer was costing is to ask for it again. The
     * four-hart race in `ROADMAP.md` §0 was measured at one run in eight on
     * the board while this returned 1 for every thread; `minikern.onetid=1`
     * is how that measurement is repeated rather than remembered. It is the
     * same kind of switch as `minikern.nopreempt` and `minikern.tlbsafe`:
     * one mechanism off, everything else unchanged. */
    return one_tid ? 1 : (int64_t)sched_current_tid();
}

static int64_t sys_gettid(struct trapframe *tf) {
    (void)tf;
    return syscall_current_tid();
}

/* Which CPUs this thread may run on.
 *
 * **Every hart that is in the scheduler**, as a bitmask with one bit per
 * hart. A runtime sizes its worker pool from this — it is where `NumCPU`
 * comes from, and `GOMAXPROCS` after it — so under-reporting here is a
 * machine that runs on one core while three sit idle, with nothing to
 * suggest anything is wrong.
 *
 * The bits are **positions, not hart ids**: a mask is a set of CPU numbers
 * 0..n-1, and this machine's hart ids are not that (the JH7110's are an S7
 * at 0 and four U74s at 1-4). Reporting hart 4 as bit 4 would describe a
 * five-CPU machine with a hole in it. */
/* `ioctl(fd, request, arg)`.
 *
 * Dispatched to the object, and **`ENOTTY` when the object has no `ioctl`**
 * rather than 0. A program uses exactly this to find out whether its output
 * is a terminal, so answering 0 for a pipe would have every pipe claim to
 * be one — and then the program emits escape sequences into a file. */
#define FIONBIO 0x5421u
#define FIONCLEX 0x5450u
#define FIOCLEX 0x5451u

/* The requests every descriptor answers, whatever it is: close-on-exec and
 * non-blocking, the same state `fcntl` sets. 1 when `request` is not one. */
static int64_t descriptor_ioctl(int32_t fd, struct file *f, uint32_t request, virt_t arg) {
    int32_t on = 0;
    switch (request) {
    case FIOCLEX:
        fd_set_cloexec(fd, true);
        return 0;
    case FIONCLEX:
        fd_set_cloexec(fd, false);
        return 0;
    case FIONBIO:
        if (uspace_copy_in(&on, arg, sizeof on) != KERR_OK) {
            return KERR_FAULT;
        }
        f->flags = on != 0 ? (f->flags | O_NONBLOCK) : (f->flags & ~O_NONBLOCK);
        return 0;
    default:
        return 1;
    }
}

static int64_t sys_ioctl(struct trapframe *tf) {
    struct file *f = fd_use((int32_t)sysarg(tf, 0));
    uint32_t request = (uint32_t)sysarg(tf, 1);
    virt_t arg = (virt_t)sysarg(tf, 2);
    int64_t rc;
    if (f == NULL) {
        return KERR_BADF;
    }
    rc = descriptor_ioctl((int32_t)sysarg(tf, 0), f, request, arg);
    if (rc != 1) {
        return rc;
    }
    return f->ops->ioctl == NULL ? KERR_NOTTY : f->ops->ioctl(f, request, arg);
}

/* ── descriptors ───────────────────────────────────────────────────────────
 *
 * Everything goes through the file layer now. It used to be a `switch` on
 * the descriptor number, which was honest while only the console and the
 * netpoller's two objects could be opened and stopped being honest the
 * moment a socket existed: a socket is a descriptor whose readiness changes,
 * and a number in a `switch` cannot be waited on.
 */

/* Opening a path. There is no filesystem in a process's view of the world,
 * so this is the short list of synthesised files in `fdobjects.c` and
 * `ENOENT` for everything else — which is the right answer for a probe and
 * one a runtime handles.
 *
 * `/dev/null` is the entry that had to exist: a runtime opens it for any
 * command whose input it was not given, so `os/exec` could not start a
 * program at all without it. */
#define OPEN_MAX_PATH SYSCALL_PATH_MAX

/* Defined with the other path helpers, below. */
static int copy_in_path_at(struct trapframe *tf, uint32_t dirfd_argno, uint32_t argno,
                           char *path);

static bool is_a_link(const char *path);

int syscall_path_at(struct trapframe *tf, uint32_t dirfd_argno, uint32_t argno, char *path,
                    bool follow) {
    int rc = copy_in_path_at(tf, dirfd_argno, argno, path);
    if (rc != KERR_OK || !follow) {
        return rc;
    }
    /* Every link but the last is resolved by now: the path is walked again only when its end is a link
     * (2027-01-02: it was walked again always, to find in nearly every case that there was nothing to follow). */
    return is_a_link(path) ? syscall_follow_last_link(path, OPEN_MAX_PATH) : KERR_OK;
}

/* **The access mode has to get through.** This once masked the flags down
 * to `O_NONBLOCK | O_CLOEXEC`, so `flags & 3` was always `O_RDONLY` and the
 * descriptor layer's write path could never be reached. `O_CREAT` and
 * `O_TRUNC` come through for the same reason: the layer below decides what
 * they mean. The path resolves against `dirfd` like every *at call's. */
static int any_readlink(const char *path, char *buf, uint32_t max, uint32_t *got);


/* Whether path, its last component not followed, is a symbolic link. */
static bool is_a_link(const char *path) {
    char target[OPEN_MAX_PATH];
    uint32_t got = 0;
    return any_readlink(path, target, sizeof target, &got) == KERR_OK;
}

/* What opening a link itself answers. O_EXCL creates, so a name that is
 * taken is taken, wherever it points: following it let a planted link choose
 * the file a program thought it had made. O_NOFOLLOW refuses. */
static int refuse_link(uint32_t flags) {
    if ((flags & O_EXCL) != 0) {
        return KERR_EXIST;
    }
    return (flags & O_DIRECTORY) != 0 ? KERR_NOTDIR : KERR_LOOP;
}

/* An open's path, its last link followed, refused or neither as the flags
 * say, and the O_DIRECTORY promise kept. */
static int path_to_open(struct trapframe *tf, uint32_t flags, char *path) {
    bool itself = (flags & O_NOFOLLOW) != 0 || (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL);
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    int rc = syscall_path_at(tf, 0, 1, path, !itself);
    if (rc == KERR_OK && itself && is_a_link(path)) {
        return refuse_link(flags);
    }
    if (rc != KERR_OK || (flags & O_DIRECTORY) == 0) {
        return rc;
    }
    rc = xfsmount_stat_full(path, &mode, &size, &nlink);
    return rc == KERR_OK && (mode & 0170000u) != 0040000u ? KERR_NOTDIR : rc;
}

/* An open of one of the caller's own /proc/self/fd/<n> whose file has no
 * path to open again by (a memfd): a new description of the same memory,
 * in the mode asked for. KERR_NXIO for every other open, which goes the
 * ordinary way (a file with a path is opened by the link's text). Another
 * process's descriptors are not reopened here. */
static int reopened_descriptor(struct trapframe *tf, uint32_t flags) {
    char path[OPEN_MAX_PATH];
    uint32_t pid = 0, n = 0;
    if ((flags & (O_NOFOLLOW | O_PATH | O_DIRECTORY)) != 0 || syscall_path_at(tf, 0, 1, path, false) != KERR_OK ||
        !procfs_fd_number(path, &pid, &n)) {
        return KERR_NXIO;
    }
    if (pid != 0 && (uspace_current() == NULL || pid != uspace_current()->pid)) {
        return KERR_NXIO;
    }
    return memfd_reopen(fd_get((int)n), flags);
}

static int64_t open_the_long_way(struct trapframe *tf);
static int resolve_path(char *path);

/* ── plain opens for reading, kept ──────────────────────────────────────────
 *
 * An open for reading of an absolute path cost 43 us of the kernel's own work, nearly all of it finding out
 * again what the last open of the same path found: where the path leads (resolved twice, 11 us), that it is
 * no device, no /proc file and no directory, and whose the file is (two more walks). What such an open found
 * is kept, by the path as the program wrote it: where it led and the file's owner and mode. The next one
 * checks the caller's right against those and makes the descriptor.
 *
 * Kept only for a regular file on this kernel's XFS, reached through no link of /proc's or of another
 * filesystem, and it stands only while nothing has changed on any filesystem since before it was looked for
 * (kernel/fschange.h). **The path is read from the program once**, for the resolving and the keeping both
 * (`sys_openat`): read twice, a program could have one file kept under another's name for everybody. Under
 * the kernel lock, as every open. */
#define OPENS_KEPT 1024u
#define OPEN_KEPT_PATH 96u

struct open_kept {
    uint64_t as_of;
    uint32_t uid, gid, mode, len;
    char raw[OPEN_KEPT_PATH];
    char led_to[OPEN_KEPT_PATH];
};

static struct open_kept opens_kept[OPENS_KEPT];
static uint64_t opens_from_memory;
static bool opens_not_kept;

void syscall_keep_opens(bool on) {
    opens_not_kept = !on;
}

uint64_t syscall_opens_from_memory(void) {
    return opens_from_memory;
}

static struct open_kept *open_slot(const char *raw, uint32_t *len) {
    uint64_t h = 0xcbf29ce484222325ull;
    uint32_t n = 0;
    for (; raw[n] != '\0'; n++) {
        h = (h ^ (uint8_t)raw[n]) * 0x100000001b3ull;
    }
    *len = n;
    return &opens_kept[(h ^ (h >> 31)) % OPENS_KEPT];
}

/* Whether the flags are a plain open for reading: nothing made, cut, refused or promised. */
static bool opens_plainly(uint32_t flags) {
    return (flags & ~(O_CLOEXEC | O_NONBLOCK | 0x8000u /* O_LARGEFILE */)) == O_RDONLY;
}

/* The open of `raw` from what the last one found: a descriptor, an error, or KERR_AGAIN when memory does
 * not say. */
static int open_from_memory(const char *raw, uint32_t flags) {
    uint32_t len = 0;
    const struct open_kept *e = open_slot(raw, &len);
    int fd;
    if (opens_not_kept || e->len != len || e->as_of != fschange_now() || __builtin_memcmp(e->raw, raw, len) != 0) {
        return KERR_AGAIN;
    }
    fd = fdobjects_open_known_file(e->led_to, flags, e->uid, e->gid, e->mode);
    if (fd >= 0) {
        file_set_path(fd_get(fd), e->led_to);
        opens_from_memory++;
    }
    return fd;
}

/* What a plain open of `raw` found, kept when it may be (above). */
static void keep_the_open(const char *raw, const char *led_to, uint64_t as_of, uint64_t links_before) {
    uint32_t len = 0, to = 0, uid = 0, gid = 0, mode = 0;
    struct open_kept *e = open_slot(raw, &len);
    while (led_to[to] != '\0') {
        to++;
    }
    if (opens_not_kept || to >= OPEN_KEPT_PATH || links_before != syscall_links_of_elsewhere() || as_of != fschange_now() ||
        !xfsmount_is_of_the_disk(raw) || !xfsmount_is_of_the_disk(led_to) ||
        xfsmount_stat(led_to, &uid, &gid, &mode) != KERR_OK || (mode & 0170000u) != 0100000u) {
        return;
    }
    *e = (struct open_kept){.as_of = as_of, .uid = uid, .gid = gid, .mode = mode, .len = len};
    __builtin_memcpy(e->raw, raw, len + 1u);
    __builtin_memcpy(e->led_to, led_to, to + 1u);
}

/* A plain open for reading of the absolute path `raw`, which was read from the program once: from memory,
 * or the long way from this very text and then kept. KERR_AGAIN for a /proc/<pid>/fd/<n>, which
 * `reopened_descriptor` must judge. */
static int open_plain(const char *raw, uint32_t flags, char *path) {
    uint64_t as_of = fschange_now(), links_before = syscall_links_of_elsewhere();
    uint32_t pid = 0, n = 0;
    int rc = open_from_memory(raw, flags);
    if (rc != KERR_AGAIN) {
        return rc;
    }
    __builtin_memcpy(path, raw, OPEN_KEPT_PATH);
    rc = resolve_path(path);
    if (rc == KERR_OK && procfs_fd_number(path, &pid, &n)) {
        return KERR_AGAIN;
    }
    rc = rc != KERR_OK || !is_a_link(path) ? rc : syscall_follow_last_link(path, OPEN_MAX_PATH);
    rc = rc != KERR_OK ? rc : fdobjects_open_path_mode(path, flags, 0);
    if (rc >= 0) {
        file_set_path(fd_get(rc), path);
        keep_the_open(raw, path, as_of, links_before);
    }
    return rc;
}

/* An O_PATH descriptor names a place: opened as for reading, and then no
 * call reads through it (`takes`, sys_io.c). */
static int64_t sys_openat(struct trapframe *tf) {
    char raw[OPEN_KEPT_PATH];
    if (opens_plainly((uint32_t)sysarg(tf, 2)) && uspace_copy_in_string(raw, sysarg(tf, 1), sizeof raw) == KERR_OK &&
        raw[0] == '/') {
        char led_to[OPEN_MAX_PATH];
        int fd = KCOST(KCOST_OPENAT_PLAIN, open_plain(raw, (uint32_t)sysarg(tf, 2), led_to));
        if (fd != KERR_AGAIN) {
            return fd;
        }
    }
    return KCOST(KCOST_OPENAT_WHOLE, open_the_long_way(tf));
}

static int64_t open_the_long_way(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    uint32_t flags = (uint32_t)sysarg(tf, 2);
    uint32_t keep = (flags & O_PATH) != 0 ? O_CLOEXEC
                                          : O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_APPEND |
                                                O_NONBLOCK | O_CLOEXEC;
    uint64_t from = timer_ns(), links_before = syscall_links_of_elsewhere();
    int rc, again;
    klock_tag(KLOCK_TAG_STEP + 0x111u); /* an open's breadcrumbs: a long hold's trail says which part it was in */
    rc = KCOST(KCOST_OPENAT_PATH, path_to_open(tf, flags, path));
    /* **Only a path that met /proc can be a descriptor's to open again** (2027-01-01: every open asked that
     * first, with a resolution of the whole path of its own). What the path led to is on a disk and no link
     * of /proc's was met on the way: it is not one. Anything else is asked as before. */
    if (rc != KERR_OK || links_before != syscall_links_of_elsewhere() || !xfsmount_is_of_the_disk(path)) {
        again = KCOST(KCOST_OPENAT_REOPENED, reopened_descriptor(tf, flags));
        if (again != KERR_NXIO) {
            return again;
        }
    }
    klock_tag(KLOCK_TAG_STEP + 0x112u);
    rc = rc != KERR_OK ? rc : KCOST(KCOST_OPENAT_OPEN, fdobjects_open_path_mode(path, flags & keep, (uint32_t)sysarg(tf, 3)));
    klock_tag(KLOCK_TAG_STEP + 0x113u);
    {
        uint64_t tail_from = kcost_now();
        slowopen_note(path, timer_ns() - from);
        if (rc >= 0) {
            struct file *f = fd_get(rc);
            file_set_path(f, path);
            f->flags |= flags & O_PATH;
        }
        kcost_add(KCOST_OPENAT_TAIL, kcost_now() - tail_from);
    }
    return rc;
}

/* `getdents64(fd, buf, count)`.
 *
 * The buffer is checked writable before the filesystem is walked, not after:
 * a walk that filled a bad pointer would have already touched the pages it
 * is not allowed to. This is the same rule every other syscall here follows
 * and the reason `uspace_can_write` exists — a bound against a constant is
 * not a permission check, which cost this kernel two security holes. */
/* How much one getdents64 fills at most: what Go asks for is 8 KiB. */
#define GETDENTS_BOUNCE 65536u

/* **Through a kernel buffer**: a listing over netfs sleeps between entries,
 * and a sibling thread could unmap the caller's buffer meanwhile — the
 * kernel would then fault on a user address, which is a panic. */
static int64_t getdents_bounced(struct file *f, virt_t to, uint32_t room) {
    uint8_t *bounce = kzalloc(room);
    int32_t n;
    if (bounce == NULL) {
        return KERR_NOMEM;
    }
    n = fdobjects_getdents(f, bounce, room);
    if (n > 0 && uspace_copy_out(to, bounce, (uint32_t)n) != KERR_OK) {
        n = KERR_FAULT;
    }
    kfree(bounce);
    return n;
}

static int64_t sys_getdents64(struct trapframe *tf) {
    struct file *f = fd_use((int32_t)sysarg(tf, 0));
    void *to = (void *)(uintptr_t)sysarg(tf, 1);
    uint64_t room = sysarg(tf, 2);
    if (f == NULL) {
        return KERR_BADF;
    }
    if (room == 0 || room > (1u << 20)) {
        return KERR_INVAL;
    }
    if (!may_write(to, (uint32_t)room)) {
        return KERR_FAULT;
    }
    return getdents_bounced(f, (virt_t)(uintptr_t)to, room > GETDENTS_BOUNCE ? GETDENTS_BOUNCE
                                                                             : (uint32_t)room);
}

/* `mkdirat(dirfd, path, mode)` and `unlinkat(dirfd, path, flags)`.
 *
 * `mkdirat` makes one directory, with the mode asked for less the umask. It
 * used to make the parents too, answer success for a name already taken and
 * give 0755 whatever was asked: a program that makes a private directory
 * (0700), or takes a lock by making one, got neither. */
/* Joins a relative path onto the working directory, in place.
 *
 * **This is what makes `chdir` a setting rather than a stored string.** The
 * whole kernel took absolute paths and answered `ENOENT` to anything else,
 * so a working directory nobody resolved against would have been the
 * "declared but never consulted" failure this tree has recorded seven
 * times. Every path-taking syscall goes through `copy_in_path`, so doing it
 * here does it once.
 *
 * `.` and `..` are resolved against the tree afterwards (`resolve_path`,
 * core/pathres.c), never collapsed as text here.
 */
static int join_onto(const char *cwd, char *path) {
    char joined[OPEN_MAX_PATH];
    uint32_t at = 0;
    uint32_t i;
    while (cwd[at] != '\0' && at + 2u < sizeof joined) {
        joined[at] = cwd[at];
        at++;
    }
    if (cwd[at] != '\0') {
        return KERR_NAMETOOLONG; /* a cwd too long to join: refused, not cut short */
    }
    if (at == 0 || joined[at - 1u] != '/') {
        joined[at++] = '/';
    }
    for (i = 0; path[i] != '\0'; i++) {
        if (at + 1u >= sizeof joined) {
            return KERR_NAMETOOLONG;
        }
        joined[at++] = path[i];
    }
    joined[at] = '\0';
    for (i = 0; i <= at; i++) {
        path[i] = joined[i];
    }
    return KERR_OK;
}

/* any_readlink reads a link wherever it lives: /proc's generated links
 * (/proc/self/exe) first, then the filesystem. */
/* Links answered by something that is not this kernel's XFS: /proc's (whose answers are the asker's own:
 * `/proc/self`, a working directory, a descriptor) and another filesystem's (which may change with no word
 * here). Whoever keeps what a path led to (kernel/statcache.h, the opens kept below) keeps nothing that was
 * reached while this moved. */
static uint64_t links_of_elsewhere;

uint64_t syscall_links_of_elsewhere(void) {
    return links_of_elsewhere;
}

static int any_readlink(const char *path, char *buf, uint32_t max, uint32_t *got) {
    int rc = procfs_is_link(path) ? procfs_readlink(path, buf, max, got) : xfsmount_readlink(path, buf, max, got);
    if (rc == KERR_OK && !xfsmount_is_of_the_disk(path)) {
        links_of_elsewhere++;
    }
    return rc;
}

static int kernel_readlink(void *self, const char *path, char *buf, uint32_t max,
                           uint32_t *got) {
    (void)self;
    return any_readlink(path, buf, max, got);
}

/* An absolute path with `.`, `..` and links resolved against the tree, in
 * place (core/pathres.c says why it is not done as text): links before the
 * last component always, the last one too when `follow`. `room` is the
 * caller's buffer, at most OPEN_MAX_PATH. */
/* **The resolver's scratch is kept, not made for each path** (the Firefox investigation, 2027-01-01: every
 * `open` and `stat` resolves its path two or three times, and each asked the heap for these bytes and gave
 * them back). A few wait here, cleared as they are taken; a taker that finds none asks the heap. Single
 * exchanges, whatever locks the caller holds. */
#define SCRATCHES_KEPT 8u
static char *kept_scratch[SCRATCHES_KEPT];

static char *take_a_scratch(void) {
    for (uint32_t i = 0; i < SCRATCHES_KEPT; i++) {
        char *s = __atomic_exchange_n(&kept_scratch[i], NULL, __ATOMIC_ACQ_REL);
        if (s != NULL) {
            (void)__builtin_memset(s, 0, PATHRES_SCRATCH + OPEN_MAX_PATH); /* in words: a byte at a time it was 2.6 us a path */
            return s;
        }
    }
    return kzalloc(PATHRES_SCRATCH + OPEN_MAX_PATH);
}

static void give_a_scratch(char *s) {
    for (uint32_t i = 0; i < SCRATCHES_KEPT; i++) {
        char *none = NULL;
        if (__atomic_compare_exchange_n(&kept_scratch[i], &none, s, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            return;
        }
    }
    kfree(s);
}

static int resolve_path_into(char *path, uint32_t room, bool follow) {
    char *scratch = take_a_scratch();
    char *out;
    int rc;
    if (scratch == NULL) {
        return KERR_NOMEM;
    }
    out = scratch + PATHRES_SCRATCH;
    rc = follow ? path_resolve_follow(path, out, room, kernel_readlink, NULL, scratch)
                : path_resolve(path, out, room, kernel_readlink, NULL, scratch);
    for (uint32_t i = 0; rc == KERR_OK && i < room; i++) {
        path[i] = out[i];
        if (out[i] == '\0') {
            break;
        }
    }
    give_a_scratch(scratch);
    return rc;
}

static int resolve_path(char *path) {
    return resolve_path_into(path, OPEN_MAX_PATH, false);
}

int syscall_program_path(char *path) {
    int rc = KERR_OK;
    if (path[0] == '\0') {
        return KERR_NOENT;
    }
    if (path[0] != '/') {
        rc = join_onto(uspace_current_cwd(), path);
    }
    return rc != KERR_OK ? rc : syscall_follow_last_link(path, OPEN_MAX_PATH);
}

/* The last component followed as well, when it is a symbolic link: what
 * `execve`, and `open` and `stat` without their no-follow flags, act on.
 * Nothing followed it — `/bin/nano -> nanog` was read as the four bytes of
 * its target, not a program, and `exec` answered ENOEXEC (2026-12-15). */
/* A path the kernel holds (absolute), resolved in place; its last component followed too when `follow`. */
int syscall_resolve(char *path, bool follow) {
    int rc = resolve_path_into(path, OPEN_MAX_PATH, false); /* the two steps `syscall_path_at` takes, in its order */
    return rc != KERR_OK || !follow || !is_a_link(path) ? rc : resolve_path_into(path, OPEN_MAX_PATH, true);
}

int syscall_follow_last_link(char *path, uint32_t room) {
    return resolve_path_into(path, room < OPEN_MAX_PATH ? room : OPEN_MAX_PATH, true);
}

static int join_onto_cwd(char *path) {
    int rc = join_onto(uspace_current_cwd(), path);
    return rc != KERR_OK ? rc : resolve_path(path);
}

/* **Relative paths resolve**, against the process's working directory. An empty path stays an error: it
 * names nothing, and `openat`'s `AT_EMPTY_PATH` is a different request this does not implement. */
static int copy_in_path(struct trapframe *tf, uint32_t argno, char *path) {
    int rc = uspace_copy_in_string(path, sysarg(tf, argno), OPEN_MAX_PATH);
    if (rc != KERR_OK) {
        return rc;
    }
    if (path[0] == '/') {
        return resolve_path(path);
    }
    return path[0] == '\0' ? KERR_NOENT : join_onto_cwd(path);
}

static int64_t sys_mkdirat(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc = copy_in_path_at(tf, 0, 1, path);
    rc = rc != KERR_OK ? rc : perm_may_change_entry(path);
    return rc != KERR_OK ? rc
                         : xfsmount_mkdir(path, xfsmount_create_permissions(
                                                    (uint32_t)sysarg(tf, 2) & 01777u));
}

/* AT_REMOVEDIR: unlinkat removes a directory only when asked to. */
#define AT_REMOVEDIR_FLAG 0x200u

/* Why `path` may not be removed the way `flags` asks: **EISDIR for a
 * directory without AT_REMOVEDIR, ENOTDIR for anything else with it**, as
 * Linux answers. Go's `os.RemoveAll` unlinks first and recurses only on
 * EISDIR; this used to remove a directory whatever was asked and answer
 * ENOTEMPTY for a full one, so RemoveAll gave up and removed nothing. */
static int unlink_kind_refusal(const char *path, uint32_t flags) {
    uint32_t mode = 0, nlink = 0;
    uint64_t size = 0;
    bool dir;
    if (flags & ~AT_REMOVEDIR_FLAG) {
        return KERR_INVAL;
    }
    if (xfsmount_is_of_the_disk(path)) {
        return KERR_OK; /* this kernel's XFS says it itself as it removes (EISDIR, ENOTDIR): no look of its own,
                         * which was a walk of the path and a search of its directory for every unlink */
    }
    if (xfsmount_stat_full(path, &mode, &size, &nlink) != KERR_OK) {
        return KERR_OK; /* the unlink itself says what is wrong */
    }
    dir = (mode & 0170000u) == 0040000u;
    if (dir && (flags & AT_REMOVEDIR_FLAG) == 0) {
        return KERR_ISDIR;
    }
    return !dir && (flags & AT_REMOVEDIR_FLAG) != 0 ? KERR_NOTDIR : KERR_OK;
}

static int64_t unlinkat_timed(struct trapframe *tf);

static int64_t sys_unlinkat(struct trapframe *tf) {
    return KCOST(KCOST_UNLINKAT_WHOLE, unlinkat_timed(tf));
}

static int64_t unlinkat_timed(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc = KCOST(KCOST_UNLINKAT_PATH, copy_in_path_at(tf, 0, 1, path));
    rc = rc != KERR_OK ? rc : KCOST(KCOST_UNLINKAT_KIND, unlink_kind_refusal(path, (uint32_t)sysarg(tf, 2)));
    rc = rc != KERR_OK ? rc : KCOST(KCOST_UNLINKAT_PERM, perm_may_change_entry(path));
    if (rc != KERR_OK) {
        return rc;
    }
    return ((uint32_t)sysarg(tf, 2) & AT_REMOVEDIR_FLAG) != 0 ? xfsmount_rmdir_path(path)
                                                               : KCOST(KCOST_UNLINK_OBJECT, fdobjects_unlink(path));
}

/* A NUL-terminated user string of fewer than `room` bytes, into out.
 * KERR_FAULT for an unreadable byte, KERR_NAMETOOLONG for no terminator. */
static int copy_in_string(virt_t at, char *out, uint32_t room) {
    return uspace_copy_in_string(out, at, room);
}

/* `AT_FDCWD`: a *at call's "relative to the working directory". */
#define AT_FDCWD_VALUE (-100)

/* A *at call's path: absolute as given, or relative to the directory
 * `dirfd` names (the working directory for `AT_FDCWD`). Go stats each entry
 * of a listing this way — `fstatat(dirfd, "null")` — so refusing relative
 * paths here made every untyped entry vanish from `os.ReadDir`. */
static int copy_in_path_at(struct trapframe *tf, uint32_t dirfd_argno, uint32_t argno,
                           char *path) {
    int32_t dirfd = (int32_t)sysarg(tf, dirfd_argno);
    const char *base;
    int rc = copy_in_string(sysarg(tf, argno), path, OPEN_MAX_PATH);
    if (rc != KERR_OK || path[0] == '/') {
        return rc != KERR_OK ? rc : resolve_path(path);
    }
    if (path[0] == '\0') {
        return KERR_NOENT;
    }
    if (dirfd == AT_FDCWD_VALUE) {
        return join_onto_cwd(path);
    }
    if (fd_use(dirfd) == NULL) {
        return KERR_BADF;
    }
    base = fdobjects_dir_path(fd_use(dirfd));
    rc = base == NULL ? KERR_NOTDIR : join_onto(base, path);
    return rc != KERR_OK ? rc : resolve_path(path);
}

/* symlinkat(target, newdirfd, linkpath).
 *
 * **The target is not a path to be validated.** It is the link's *contents*,
 * and a relative symlink is both legal and common — `../bin/sh` is the
 * ordinary case. So it is copied in with no leading-slash requirement, which
 * `copy_in_path` would impose, and that is why this reads it by hand.
 */
static int64_t sys_symlinkat(struct trapframe *tf) {
    char target[OPEN_MAX_PATH];
    char link[OPEN_MAX_PATH];
    virt_t at = sysarg(tf, 0);
    int rc;
    rc = copy_in_string(at, target, OPEN_MAX_PATH);
    if (rc != KERR_OK) {
        return rc;
    }
    if (target[0] == '\0') {
        return KERR_INVAL;
    }
    rc = copy_in_path_at(tf, 1, 2, link);
    rc = rc != KERR_OK ? rc : perm_may_change_entry(link);
    return rc != KERR_OK ? rc : xfsmount_symlink(link, target);
}

/* What `mount` hands a filesystem type it does not know itself: the
 * composition root's, because the transports (netfs over TCP) live above
 * this layer. NULL: nothing but the boot-time mounts. */
static int (*mount_hook)(const char *fstype, const char *source, const char *target,
                         const char *data);

void syscall_set_mount_hook(int (*hook)(const char *fstype, const char *source,
                                        const char *target, const char *data)) {
    mount_hook = hook;
}

/* The mount type and source are short: "netfs" and "a.b.c.d:port". */
#define MOUNT_ARG_MAX 64u
/* The option string: an overlay's two layer paths and their keys. */
#define MOUNT_DATA_MAX 600u

/* The fifth argument, a string of options, or "" when it is NULL. */
static int copy_in_mount_data(virt_t at, char *out, uint32_t room) {
    out[0] = '\0';
    return at == 0 ? KERR_OK : copy_in_string(at, out, room);
}

/* MS_RDONLY, the one mount flag read. */
#define MOUNT_FLAG_RDONLY 1u

/* A source naming a block volume: "/dev/<name>", as on Linux. */
static bool is_device_source(const char *source) {
    return source[0] == '/' && source[1] == 'd' && source[2] == 'e' && source[3] == 'v' &&
           source[4] == '/' && source[5] != '\0';
}

/* mount(source, target, fstype, flags, data): `CAP_SYS_ADMIN`, as on Linux.
 * A `/dev/<volume>` source is a block volume (`volumes_mount_named`, which
 * reads MS_RDONLY); anything else goes to the type's hook with its data (an
 * overlay's layers, a netfs server). */
static int64_t sys_mount(struct trapframe *tf) {
    fschange_note(); /* what a path is on changes */
    char source[MOUNT_ARG_MAX], fstype[MOUNT_ARG_MAX], target[OPEN_MAX_PATH];
    char *data;
    int rc;
    if (!uspace_capable(CAP_SYS_ADMIN)) {
        return KERR_PERM;
    }
    data = kzalloc(MOUNT_DATA_MAX);
    rc = data == NULL ? KERR_NOMEM : copy_in_string(sysarg(tf, 0), source, sizeof source);
    rc = rc != KERR_OK ? rc : copy_in_path(tf, 1, target);
    rc = rc != KERR_OK ? rc : copy_in_string(sysarg(tf, 2), fstype, sizeof fstype);
    rc = rc != KERR_OK ? rc : copy_in_mount_data(sysarg(tf, 4), data, MOUNT_DATA_MAX);
    if (rc == KERR_OK && is_device_source(source)) {
        rc = volumes_mount_named(source + 5, target, fstype,
                                 (sysarg(tf, 3) & MOUNT_FLAG_RDONLY) != 0);
    } else if (rc == KERR_OK) {
        rc = mount_hook != NULL ? mount_hook(fstype, source, target, data) : KERR_NODEV;
    }
    kfree(data);
    xfsmount_forget_names(); /* paths under the target are another filesystem's now */
    return rc;
}

/* umount2(target, flags): takes the mount at exactly `target` out of the
 * table. The root XFS is not in it and cannot be unmounted. */
static int64_t sys_umount2(struct trapframe *tf) {
    fschange_note(); /* what a path is on changes */
    char target[OPEN_MAX_PATH];
    int rc;
    if (!uspace_capable(CAP_SYS_ADMIN)) {
        return KERR_PERM;
    }
    rc = copy_in_path(tf, 0, target);
    if (rc != KERR_OK) {
        return rc;
    }
    filepages_forget_volume(0); /* idle files' pages name a volume that may be going */
    xfsmount_forget_names();    /* and so do the names kept */
    return volumes_is_mount_point(target) ? volumes_umount(target) : vfs_umount(target);
}

/* readlinkat(dirfd, path, buf, bufsiz).
 *
 * Returns the number of bytes placed and **writes no terminator**, which is
 * readlink(2)'s contract and the part every first implementation gets wrong:
 * a caller that trusted a NUL would read past the target into whatever its
 * buffer held before. */
static int64_t sys_readlinkat(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    char target[OPEN_MAX_PATH];
    virt_t out = sysarg(tf, 2);
    uint64_t room = sysarg(tf, 3);
    uint32_t got = 0;
    int rc = copy_in_path_at(tf, 0, 1, path);
    if (rc != KERR_OK) {
        return rc;
    }
    if (room == 0) {
        return KERR_INVAL;
    }
    rc = any_readlink(path, target, room < sizeof target ? (uint32_t)room : sizeof target, &got);
    if (rc != KERR_OK) {
        return rc;
    }
    if (uspace_copy_out(out, target, got) != KERR_OK) {
        return KERR_FAULT;
    }
    return (int64_t)got;
}

/* linkat(olddirfd, oldpath, newdirfd, newpath, flags): a second name for a
 * file that already exists. The filesystem has had this since hard links
 * were tested on the board; it was simply never exposed. */
static int64_t sys_linkat(struct trapframe *tf) {
    char from[OPEN_MAX_PATH];
    char to[OPEN_MAX_PATH];
    int rc = copy_in_path_at(tf, 0, 1, from);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = copy_in_path_at(tf, 2, 3, to);
    rc = rc != KERR_OK ? rc : perm_may_change_entry(to);
    return rc != KERR_OK ? rc : xfsmount_link_path(from, to);
}

/* renameat2(olddirfd, oldpath, newdirfd, newpath, flags).
 *
 * `RENAME_NOREPLACE` is decided inside the filesystem's lock, so nothing can
 * take the name between the look and the move. `RENAME_EXCHANGE` is refused
 * as a filesystem without it refuses: EINVAL. */
#define RENAME_NOREPLACE 1ull

static int64_t sys_renameat2(struct trapframe *tf) {
    char from[OPEN_MAX_PATH];
    char to[OPEN_MAX_PATH];
    uint64_t flags = sysarg(tf, 4);
    int rc;
    if ((flags & ~RENAME_NOREPLACE) != 0) {
        return KERR_INVAL;
    }
    rc = copy_in_path_at(tf, 0, 1, from);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = copy_in_path_at(tf, 2, 3, to);
    rc = rc != KERR_OK ? rc : perm_may_change_entry(from);
    rc = rc != KERR_OK ? rc : perm_may_change_entry(to);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = flags != 0 ? xfsmount_rename_new(from, to) : xfsmount_rename_path(from, to);
    return rc;
}

/* sethostname(name, len): root's (CAP_SYS_ADMIN, as Linux asks), the name
 * copied in whole before anything changes, so a fault leaves the old one. */
static int64_t sys_sethostname(struct trapframe *tf) {
    char name[UTS_NAME_MAX];
    uint64_t len = sysarg(tf, 1);
    if (!uspace_capable(CAP_SYS_ADMIN)) {
        return KERR_PERM;
    }
    if (len > UTS_NAME_MAX) {
        return KERR_INVAL;
    }
    if (len > 0u && uspace_copy_in(name, sysarg(tf, 0), (uint32_t)len) != KERR_OK) {
        return KERR_FAULT;
    }
    return utsname_set_host(name, (uint32_t)len);
}

/* fchmodat(dirfd, path, mode, flags) and fchownat(dirfd, path, uid, gid, flags).
 *
 * **The two the init work asked for by name.** A service file saying
 * `dirs = ["/run/httpd:0750:www"]` could create the directory and neither
 * set its mode nor its owner, so init logged that it could not — a
 * directory asked to be 0750 and left 0755 is a security difference the
 * admin had to be told about. Now it can be honoured.
 *
 * **fchmodat has three arguments at the system call**, whatever the C
 * function's four suggest: Linux's call number 53 takes no flags (the
 * library works `AT_SYMLINK_NOFOLLOW` out itself, and the call with flags
 * is the later fchmodat2, which this kernel does not have). musl's `chmod`
 * passes three, so the fourth register holds whatever was there: reading it
 * as flags refused a `chmod` on a new folder with "not supported" whenever
 * that register was not zero (found 2026-12-30 by the screenshot tool).
 * fchownat does take flags, and refuses any it is asked for.
 */
static int64_t sys_fchmodat(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc = copy_in_path_at(tf, 0, 1, path);
    rc = rc != KERR_OK ? rc : perm_may_chmod(path);
    return rc != KERR_OK ? rc : xfsmount_chmod_path(path, (uint32_t)sysarg(tf, 2));
}

/* The path behind a file or directory descriptor, copied out of the object:
 * the check that follows can sleep. KERR_BADF for one with no path. */
static int descriptor_path(int32_t fd, char *out) {
    const char *path = fdobjects_file_path(fd);
    if (path == NULL) {
        return KERR_BADF;
    }
    for (uint32_t i = 0; i < OPEN_MAX_PATH; i++) {
        out[i] = path[i];
        if (path[i] == '\0') {
            return KERR_OK;
        }
    }
    return KERR_NAMETOOLONG;
}

/* fchmod(fd, mode): fchmodat's check and change, on the path the
 * descriptor was opened from. Go's `File.Chmod` is this call; without it a
 * program that tightens a file it just created (a key, a config written
 * 0600) failed with ENOSYS. `EBADF` for a descriptor with no path. */
static int64_t sys_fchmod(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc = descriptor_path((int32_t)sysarg(tf, 0), path);
    rc = rc != KERR_OK ? rc : perm_may_chmod(path);
    return rc != KERR_OK ? rc : xfsmount_chmod_path(path, (uint32_t)sysarg(tf, 1));
}

static int64_t sys_fchown(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    uint32_t uid = (uint32_t)sysarg(tf, 1), gid = (uint32_t)sysarg(tf, 2);
    int rc = descriptor_path((int32_t)sysarg(tf, 0), path);
    rc = rc != KERR_OK ? rc : perm_may_chown(path, uid, gid);
    return rc != KERR_OK ? rc : xfsmount_chown_path(path, uid, gid);
}

static int64_t sys_fchownat(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc;
    if (sysarg(tf, 4) != 0) {
        return KERR_NOTSUP;
    }
    rc = copy_in_path_at(tf, 0, 1, path);
    rc = rc != KERR_OK ? rc : perm_may_chown(path, (uint32_t)sysarg(tf, 2), (uint32_t)sysarg(tf, 3));
    return rc != KERR_OK ? rc
                         : xfsmount_chown_path(path, (uint32_t)sysarg(tf, 2),
                                               (uint32_t)sysarg(tf, 3));
}

/* lseek(fd, offset, whence) — a position, for the descriptors that have one.
 *
 * The roadmap listed this among a dozen missing file syscalls and it is the
 * one a userland misses first: anything that reads a header and then jumps
 * to what the header pointed at needs it, and without it a program can only
 * read forwards from the beginning.
 */
static int64_t sys_lseek(struct trapframe *tf) {
    uint64_t where = 0;
    int rc = fdobjects_seek((int32_t)sysarg(tf, 0), (int64_t)sysarg(tf, 1),
                            (uint32_t)sysarg(tf, 2), &where);
    return rc != KERR_OK ? rc : (int64_t)where;
}

/* fsync(fd) and fdatasync(fd) — get it onto the disk.
 *
 * **The same function for both, and that is correct rather than lazy.**
 * `fdatasync` is permitted to skip metadata that is not needed to read the
 * data back; this kernel's write path updates the inode in the same
 * transaction as the extents, so there is no metadata it *could* skip. A
 * separate implementation would be two names for one behaviour with a chance
 * of them diverging.
 *
 * The descriptor is checked so that a program syncing a closed or wrong fd
 * is told, rather than being given a success it can draw conclusions from.
 * It used to be checked against read snapshots only, so every descriptor
 * opened for writing — the only kind with anything to sync — was EBADF.
 */
/* sync() and syncfs(fd): everything programs wrote to the filesystems, and
 * the filesystems to their devices (kernel/filepages.h). sync cannot fail,
 * as on Linux; syncfs says what went wrong, and takes any open descriptor. */
static int64_t sys_sync(struct trapframe *tf) {
    (void)tf;
    (void)xfsmount_flush();
    return 0;
}

static int64_t sys_syncfs(struct trapframe *tf) {
    int rc = fd_use((int32_t)sysarg(tf, 0)) == NULL ? KERR_BADF : xfsmount_flush();
    return rc == KERR_NODEV ? 0 : rc;
}

static int64_t sys_fsync(struct trapframe *tf) {
    return fdobjects_sync((int32_t)sysarg(tf, 0));
}

/* statfs(path, buf) — how much room is left.
 *
 * The fields are written by offset rather than through a struct, for the
 * reason every other ABI structure in this file is: the layout is Linux's
 * and a compiler's idea of it has differed here before. `f_type` is XFS's
 * own magic, because a program that checks it is asking what filesystem
 * this is and the honest answer is XFS.
 */
#define STATFS_BYTES 120u
#define STATFS_TYPE 0u
#define STATFS_BSIZE 8u
#define STATFS_BLOCKS 16u
#define STATFS_BFREE 24u
#define STATFS_BAVAIL 32u
#define STATFS_FILES 40u
#define STATFS_FFREE 48u
#define STATFS_NAMELEN 64u /* after f_fsid; it was written into f_frsize */
#define STATFS_FRSIZE 72u
#define XFS_SUPER_MAGIC 0x58465342u /* "XFSB" */

/* The file system `path` is on, described into the caller's buffer. */
static int64_t statfs_of(const char *path, uint64_t user_buffer) {
    uint8_t out[STATFS_BYTES] = {0};
    struct xfs_counters c = {0};
    int rc = xfsmount_counters(path, &c);
    if (rc != KERR_OK) {
        return rc;
    }
    put_stat_u64(out, STATFS_TYPE, XFS_SUPER_MAGIC);
    put_stat_u64(out, STATFS_BSIZE, c.blocksize);
    put_stat_u64(out, STATFS_BLOCKS, c.blocks);
    put_stat_u64(out, STATFS_BFREE, c.free_blocks);
    /* **`bavail` equals `bfree` here, and that is true rather than lazy.**
     * They differ on systems that reserve a fraction for root; this kernel
     * reserves none, so a smaller `bavail` would be an invention. */
    put_stat_u64(out, STATFS_BAVAIL, c.free_blocks);
    put_stat_u64(out, STATFS_FILES, c.inodes);
    put_stat_u64(out, STATFS_FFREE, c.free_inodes);
    put_stat_u64(out, STATFS_NAMELEN, 255u);
    put_stat_u64(out, STATFS_FRSIZE, c.blocksize);
    return uspace_copy_out(user_buffer, out, STATFS_BYTES) == KERR_OK ? 0 : KERR_FAULT;
}

static int64_t sys_statfs(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc = copy_in_path(tf, 0, path);
    return rc != KERR_OK ? rc : statfs_of(path, sysarg(tf, 1));
}

/* fstatfs(fd, buf): statfs for the path the descriptor was opened from.
 * libarchive asks it of every folder it walks when it packs one, and gave
 * up on the first without it ("statfs failed: Function not implemented",
 * 2026-12-30); musl's fstatvfs is this call too. */
static int64_t sys_fstatfs(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    int rc = descriptor_path((int32_t)sysarg(tf, 0), path);
    return rc != KERR_OK ? rc : statfs_of(path, sysarg(tf, 1));
}

/* umask(mask) — the bits a create must not grant.
 *
 * Returns the previous value, which is the only way to read it: there is no
 * `getumask`, so a program that wants to know sets it and sets it back. That
 * is the ABI and not an oversight to improve on.
 */
static int64_t sys_umask(struct trapframe *tf) {
    struct uproc *me = uspace_current();
    uint32_t was;
    if (me == NULL) {
        return KERR_SRCH;
    }
    was = me->umask;
    me->umask = (uint32_t)sysarg(tf, 0) & 07777u;
    return (int64_t)was;
}

/* truncate(path, length) and ftruncate(fd, length).
 *
 * **`ftruncate` resolves through the descriptor's path rather than its
 * inode**, because a descriptor here remembers the file it was opened from
 * and the filesystem's truncate takes an inode it looks up itself. That is
 * a real limitation and worth naming: a file unlinked while open would be
 * truncated by name and the name is gone, so this answers ENOENT where
 * Linux would shorten the file the descriptor still holds. Nothing in this
 * userland does that, and saying so beats a comment claiming parity.
 */
static int64_t sys_truncate(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    bool exists = false;
    int rc = copy_in_path(tf, 0, path);
    rc = rc != KERR_OK ? rc : perm_may_write(path, &exists);
    return rc != KERR_OK ? rc : (exists ? xfsmount_truncate_path(path, sysarg(tf, 1)) : KERR_NOENT);
}

static int64_t sys_ftruncate(struct trapframe *tf) {
    const char *path = fdobjects_path_of((int32_t)sysarg(tf, 0));
    struct file *f = fd_use((int32_t)sysarg(tf, 0));
    int rc;
    if (f == NULL) {
        return KERR_BADF;
    }
    if ((path == NULL && f->ops->truncate == NULL) || (int64_t)sysarg(tf, 1) < 0) {
        return KERR_INVAL; /* not open for writing, or no length */
    }
    if (f->ops->truncate != NULL) {
        return f->ops->truncate(f, sysarg(tf, 1));
    }
    rc = fdobjects_truncate((int32_t)sysarg(tf, 0), sysarg(tf, 1)); /* in the cache, when its pages are there */
    return rc != KERR_NOTSUP ? rc : xfsmount_truncate_path(path, sysarg(tf, 1));
}

#define FALLOC_KEEP_SIZE 1u /* FALLOC_FL_KEEP_SIZE */
#define FALLOC_MAX ((uint64_t)1 << 62) /* past any size an object here may have: keeps offset + len from wrapping */

/* fallocate(fd, mode, offset, len), Linux's contract for mode 0 on an object
 * that can be sized (memfd, shared memory): when offset + len lies past its
 * end, it grows to there, as ftruncate would (its seals honoured: EPERM). Its
 * pages come at their first use, as all here do; a later write cannot fail
 * for space that was promised, as nothing was. Any other mode, and objects
 * without a size of their own (a file on disk, a pipe), are EOPNOTSUPP:
 * refused rather than pretended, which is what Linux answers where a
 * filesystem cannot do it. musl's posix_fallocate (weston's buffers, GTK's)
 * passes that on. */
static int64_t sys_fallocate(struct trapframe *tf) {
    struct file *f = fd_use((int32_t)sysarg(tf, 0));
    int64_t offset = (int64_t)sysarg(tf, 2), len = (int64_t)sysarg(tf, 3);
    uint64_t end;
    if (f == NULL || (f->flags & O_ACCMODE) == O_RDONLY) {
        return KERR_BADF;
    }
    if (offset < 0 || len <= 0) {
        return KERR_INVAL;
    }
    if ((uint32_t)sysarg(tf, 1) == FALLOC_KEEP_SIZE) {
        /* Room asked for and the size left alone: for a file on this kernel's XFS a word to the
         * allocator about how large it will be (plan K10.11), which is all "allocate, keep the
         * size" can honestly promise here. */
        return fdobjects_expect_size((int32_t)sysarg(tf, 0), (uint64_t)offset + (uint64_t)len);
    }
    if ((uint32_t)sysarg(tf, 1) != 0 || f->ops->truncate == NULL || f->ops->size == NULL) {
        return KERR_NOTSUP;
    }
    end = (uint64_t)offset + (uint64_t)len;
    if ((uint64_t)offset >= FALLOC_MAX || (uint64_t)len >= FALLOC_MAX) {
        return KERR_FBIG;
    }
    return end > f->ops->size(f) ? f->ops->truncate(f, end) : KERR_OK;
}

/* chdir(path) and getcwd(buf, size).
 *
 * `chdir` checks that the path is there and is a directory **before**
 * storing it, because a working directory that does not exist turns every
 * later relative path into a confusing failure far from the mistake. The
 * check belongs here rather than in `uspace`: that module knows nothing
 * about filesystems, and `xfsmount` depends on it rather than the reverse.
 */
static int64_t sys_chdir(struct trapframe *tf) {
    char path[OPEN_MAX_PATH];
    uint32_t mode = 0;
    uint64_t size = 0;
    uint32_t nlink = 0;
    int rc = copy_in_path(tf, 0, path);
    rc = rc != KERR_OK ? rc : syscall_follow_last_link(path, sizeof path);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = xfsmount_stat_full(path, &mode, &size, &nlink);
    if (rc != KERR_OK) {
        return rc;
    }
    if ((mode & 0170000u) != 0040000u) {
        return KERR_NOTDIR;
    }
    return uspace_set_cwd(path);
}

static int64_t sys_fchdir(struct trapframe *tf) {
    struct file *f = fd_use((int32_t)sysarg(tf, 0));
    const char *path = fdobjects_dir_path(f);
    if (f == NULL) {
        return KERR_BADF;
    }
    return path == NULL ? KERR_NOTDIR : uspace_set_cwd(path);
}

/* getcwd returns the **length including the terminator**, which is what
 * Linux does and is not the obvious choice: a caller that treated it as the
 * string length would strip the last character of the path. */
static int64_t sys_getcwd(struct trapframe *tf) {
    const char *cwd = uspace_current_cwd();
    uint64_t room = sysarg(tf, 1);
    uint32_t n = 0;
    while (cwd[n] != '\0') {
        n++;
    }
    if (room < (uint64_t)n + 1u) {
        return KERR_RANGE;
    }
    if (uspace_copy_out(sysarg(tf, 0), cwd, n + 1u) != KERR_OK) {
        return KERR_FAULT;
    }
    return (int64_t)n + 1;
}

static int64_t sys_eventfd2(struct trapframe *tf) {
    return fdobjects_open_eventfd(sysarg(tf, 0), (uint32_t)sysarg(tf, 1) & O_NONBLOCK);
}

/* memfd_create(name, flags). The name only has to make sense: it is nowhere
 * shown. */
static int64_t sys_memfd_create(struct trapframe *tf) {
    char name[MEMFD_NAME_ROOM];
    int rc = copy_in_string(sysarg(tf, 0), name, sizeof name);
    if (rc != KERR_OK) {
        return rc == KERR_NAMETOOLONG ? KERR_INVAL : rc;
    }
    return memfd_open((uint32_t)sysarg(tf, 1));
}

static int64_t sys_epoll_create1(struct trapframe *tf) {
    return fdobjects_open_epoll((uint32_t)sysarg(tf, 0) & O_CLOEXEC);
}

static int64_t sys_epoll_ctl(struct trapframe *tf) {
    const struct user_epoll_event *event =
        (const struct user_epoll_event *)(uintptr_t)sysarg(tf, 3);
    if (event != NULL && !may_read(event, sizeof *event)) {
        return KERR_FAULT;
    }
    return fdobjects_epoll_ctl((int32_t)sysarg(tf, 0), (int32_t)sysarg(tf, 1),
                               (int32_t)sysarg(tf, 2), event);
}

/* ── ppoll and pselect6 ────────────────────────────────────────────────────
 *
 * Both are the same question asked two ways — which of these descriptors is
 * ready — and both answer it from each object's own `poll`, the readiness
 * `epoll` already uses. An object without one (a regular file) is always
 * ready, as on Linux. A wait sleeps in slices on the poller key, so a
 * readiness change ends it at once and what tells nobody within a slice.
 */

#define POLLNVAL 0x020u
#define POLL_MAX_FDS 256u
#define SELECT_MAX_FDS 1024u
/* How long a wait sleeps before it looks again by itself: a net under a
 * readiness change that told nobody, since every pollable object wakes the
 * poller key when it becomes ready. At 1 ms it was a thousand wakes a
 * second for each waiting thread, and Firefox has dozens. */
#define POLL_SLICE_NS 50000000ull

struct user_pollfd {
    int32_t fd;
    int16_t events;
    int16_t revents;
};

struct user_timespec_rq {
    int64_t sec;
    int64_t nsec;
};

/* What a descriptor is ready for now; POLLNVAL when it is not open. */
static uint32_t ready_of(int32_t fd) {
    struct file *f = fd_get(fd);
    if (f == NULL) {
        return POLLNVAL;
    }
    pollwait_met(f); /* a waiter about to sleep is woken when this one changes */
    return f->ops->poll != NULL ? f->ops->poll(f) : (EPOLLIN | EPOLLOUT);
}

/* A scan of whatever is being waited on: how many are ready. */
typedef int64_t (*ready_scan)(void *ctx);

/* One look at what is waited on, its files collected into w's filter
 * (kernel/pollwait.h). False when there is no filter to trust: no record,
 * or another waiter's look began inside this one. */
static bool look_at_it(struct pollwaiter *w, ready_scan scan, void *ctx, int64_t *found) {
    if (w == NULL) {
        *found = scan(ctx);
        return false;
    }
    pollwait_look(w);
    *found = scan(ctx);
    return pollwait_looked(w);
}

/* Scans until something is ready, the deadline passes (0 = never), or a
 * signal is pending (KERR_INTR). Runs to 28 lines: the loop's two exits set
 * the result and must reach the one place the record is given back, and a
 * split would carry the record, the scan, its context and the deadline
 * across (Rule 11, Parameters). */
static int64_t wait_ready(ready_scan scan, void *ctx, uint64_t deadline) {
    struct pollwaiter *w = pollwait_begin();
    int64_t found;
    for (;;) {
        uint64_t now, until;
        bool filtered = look_at_it(w, scan, ctx, &found);
        now = timer_ns();
        if (found != 0 || (deadline != 0 && now >= deadline)) {
            break;
        }
        if (sched_signal_pending()) {
            found = KERR_INTR;
            break;
        }
        until = deadline != 0 && deadline < now + POLL_SLICE_NS ? deadline : now + POLL_SLICE_NS;
        if (filtered) {
            pollwait_sleep(w, until); /* woken by a change of what the look met */
        } else {
            (void)sched_futex_wait(SCHED_POLLER_KEY, until); /* by any change */
        }
    }
    if (w != NULL) {
        pollwait_end(w);
    }
    return found;
}

/* ── epoll_pwait ──────────────────────────────────────────────────────── */

struct epoll_wait {
    int32_t epfd;
    struct user_epoll_event *out;
    uint32_t max;
};

static int64_t scan_epoll(void *ctx) {
    struct epoll_wait *w = ctx;
    return fdobjects_epoll_collect(w->epfd, w->out, w->max);
}

/* Waiting for readiness, properly: what is ready is reported, and when
 * nothing is the caller sleeps **in here** until something is, the timeout
 * passes or a signal comes (EINTR). It used to return 0 at the first wake of
 * the poller key, which every readiness change anywhere gives, and after
 * 10 ms of a wait "for ever": a program with thirty polling threads
 * (Firefox) then came back for nothing 9,400 times a second, and the kernel
 * lock was held 80% of the time. */
static int64_t sys_epoll_pwait(struct trapframe *tf) {
    struct epoll_wait w = {.epfd = (int32_t)sysarg(tf, 0),
                           .out = (struct user_epoll_event *)(uintptr_t)sysarg(tf, 1),
                           .max = (uint32_t)sysarg(tf, 2)};
    int64_t timeout_ms = (int64_t)(int32_t)sysarg(tf, 3);
    int64_t found;
    if (w.max == 0 || !may_write(w.out, (uint64_t)w.max * sizeof *w.out)) {
        return KERR_FAULT;
    }
    w.max = w.max > 64u ? 64u : w.max;
    found = scan_epoll(&w);
    if (found != 0 || timeout_ms == 0) {
        return found;
    }
    syscall_trace_sleep(timeout_ms < 0 ? "epoll_pwait (indefinite)" : "epoll_pwait",
                        timeout_ms < 0 ? 0 : (uint64_t)timeout_ms * 1000000ull);
    return wait_ready(scan_epoll, &w, timeout_ms < 0 ? 0 : timer_ns() + (uint64_t)timeout_ms * 1000000ull);
}

/* A timespec argument as a deadline: 0 for NULL (wait for ever), `now` for
 * a zero timeout (only look). */
static int deadline_from(virt_t at, uint64_t *deadline) {
    struct user_timespec_rq ts;
    *deadline = 0;
    if (at == 0) {
        return KERR_OK;
    }
    if (uspace_copy_in(&ts, at, sizeof ts) != KERR_OK) {
        return KERR_FAULT;
    }
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000) {
        return KERR_INVAL;
    }
    if ((uint64_t)ts.sec > (UINT64_MAX / 2u) / 1000000000ull) {
        return KERR_OK; /* longer than the machine will run: wait for ever */
    }
    *deadline = timer_ns() + (uint64_t)ts.sec * 1000000000ull + (uint64_t)ts.nsec;
    return KERR_OK;
}

/* The time left until deadline, written back as Linux does for both calls. */
static void write_back_left(virt_t at, uint64_t deadline) {
    uint64_t now = timer_ns(), left = deadline > now ? deadline - now : 0;
    struct user_timespec_rq ts = {(int64_t)(left / 1000000000ull), (int64_t)(left % 1000000000ull)};
    if (at != 0) {
        (void)uspace_copy_out(at, &ts, sizeof ts);
    }
}

/* The mask a call asks to wait under, swapped in; its previous one in old.
 * **Restored before the call returns**, which is an approximation: Linux
 * keeps it until a handler runs, so a signal only the temporary mask lets
 * through is reported here as EINTR and then delivered under the old mask. */
static int swap_mask(virt_t at, uint64_t *old, bool *swapped) {
    uint64_t set = 0;
    *swapped = false;
    if (at == 0) {
        return KERR_OK;
    }
    if (uspace_copy_in(&set, at, sizeof set) != KERR_OK) {
        return KERR_FAULT;
    }
    *swapped = true;
    return signal_mask(SIG_SETMASK, &set, old);
}

struct poll_set {
    struct user_pollfd *fds;
    uint32_t n;
};

static int64_t scan_pollfds(void *ctx) {
    struct poll_set *p = ctx;
    int64_t found = 0;
    for (uint32_t i = 0; i < p->n; i++) {
        uint32_t want = (uint16_t)p->fds[i].events | EPOLLERR | EPOLLHUP | POLLNVAL;
        uint32_t got = p->fds[i].fd < 0 ? 0u : ready_of(p->fds[i].fd) & want;
        p->fds[i].revents = (int16_t)got;
        found += got != 0 ? 1 : 0;
    }
    return found;
}

/* What both calls do once their arguments are in: swap the mask, wait,
 * put the mask back, report the time left. */
static int64_t wait_under_mask(ready_scan scan, void *ctx, virt_t timeout, virt_t mask) {
    uint64_t deadline = 0, old = 0;
    bool swapped = false;
    int64_t rc = deadline_from(timeout, &deadline);
    rc = rc != KERR_OK ? rc : swap_mask(mask, &old, &swapped);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = wait_ready(scan, ctx, deadline);
    if (swapped && rc == KERR_INTR) {
        signal_restore_mask_later(old); /* until the interrupting signal's handler has run */
    } else if (swapped) {
        (void)signal_mask(SIG_SETMASK, &old, NULL);
    }
    if (timeout != 0) {
        write_back_left(timeout, deadline);
    }
    return rc;
}

/* ppoll(fds, nfds, tmo_p, sigmask, sigsetsize). */
static int64_t sys_ppoll(struct trapframe *tf) {
    struct poll_set p = {.n = (uint32_t)sysarg(tf, 1)};
    uint64_t bytes = (uint64_t)p.n * sizeof *p.fds;
    int64_t rc;
    if (p.n > POLL_MAX_FDS || (sysarg(tf, 3) != 0 && sysarg(tf, 4) != 8u)) {
        return KERR_INVAL; /* sigsetsize is 8 on this architecture */
    }
    p.fds = kzalloc(bytes == 0 ? 1u : (uint32_t)bytes);
    if (p.fds == NULL) {
        return KERR_NOMEM;
    }
    rc = uspace_copy_in(p.fds, sysarg(tf, 0), (uint32_t)bytes) == KERR_OK ? KERR_OK : KERR_FAULT;
    rc = rc != KERR_OK ? rc : wait_under_mask(scan_pollfds, &p, sysarg(tf, 2), sysarg(tf, 3));
    if (rc >= 0 && uspace_copy_out(sysarg(tf, 0), p.fds, (uint32_t)bytes) != KERR_OK) {
        rc = KERR_FAULT;
    }
    kfree(p.fds);
    return rc;
}

/* The three sets select takes, in and out. A NULL set is absent. */
struct select_set {
    uint32_t n;
    uint64_t in[3][SELECT_MAX_FDS / 64u];
    uint64_t out[3][SELECT_MAX_FDS / 64u];
};

static int64_t scan_selects(void *ctx) {
    static const uint32_t wants[3] = {EPOLLIN | EPOLLHUP | EPOLLERR, EPOLLOUT | EPOLLERR, EPOLLPRI};
    struct select_set *s = ctx;
    int64_t found = 0;
    for (uint32_t k = 0; k < 3u; k++) {
        for (uint32_t w = 0; w < SELECT_MAX_FDS / 64u; w++) {
            s->out[k][w] = 0;
        }
    }
    for (uint32_t fd = 0; fd < s->n; fd++) {
        uint64_t bit = 1ull << (fd % 64u);
        uint32_t ready = 0;
        bool asked = false;
        for (uint32_t k = 0; k < 3u; k++) {
            asked = asked || (s->in[k][fd / 64u] & bit) != 0;
        }
        ready = asked ? ready_of((int32_t)fd) : 0u;
        if ((ready & POLLNVAL) != 0) {
            return KERR_BADF; /* select, unlike poll, fails on a closed descriptor */
        }
        for (uint32_t k = 0; k < 3u; k++) {
            if ((s->in[k][fd / 64u] & bit) != 0 && (ready & wants[k]) != 0) {
                s->out[k][fd / 64u] |= bit;
                found++;
            }
        }
    }
    return found;
}

/* Copies the sets select was given in (absent ones stay empty). */
static int copy_in_sets(struct trapframe *tf, struct select_set *s) {
    uint32_t bytes = ((s->n + 63u) / 64u) * 8u;
    for (uint32_t k = 0; k < 3u; k++) {
        virt_t at = sysarg(tf, 1u + k);
        if (at != 0 && uspace_copy_in(s->in[k], at, bytes) != KERR_OK) {
            return KERR_FAULT;
        }
    }
    return KERR_OK;
}

static int copy_out_sets(struct trapframe *tf, const struct select_set *s) {
    uint32_t bytes = ((s->n + 63u) / 64u) * 8u;
    for (uint32_t k = 0; k < 3u; k++) {
        virt_t at = sysarg(tf, 1u + k);
        if (at != 0 && uspace_copy_out(at, s->out[k], bytes) != KERR_OK) {
            return KERR_FAULT;
        }
    }
    return KERR_OK;
}

/* pselect6's last argument: {const sigset_t *ss; size_t ss_len}. */
static int select_mask_of(virt_t at, virt_t *mask) {
    uint64_t pair[2] = {0, 0};
    *mask = 0;
    if (at != 0 && uspace_copy_in(pair, at, sizeof pair) != KERR_OK) {
        return KERR_FAULT;
    }
    *mask = (virt_t)pair[0];
    return pair[0] != 0 && pair[1] != 8u ? KERR_INVAL : KERR_OK; /* sigsetsize is 8 here */
}

/* pselect6(nfds, readfds, writefds, exceptfds, timeout, sigmask_pair). */
static int64_t sys_pselect6(struct trapframe *tf) {
    struct select_set *s;
    virt_t mask = 0;
    int64_t rc;
    if (sysarg(tf, 0) > SELECT_MAX_FDS) {
        return KERR_INVAL;
    }
    s = kzalloc(sizeof *s);
    if (s == NULL) {
        return KERR_NOMEM;
    }
    s->n = (uint32_t)sysarg(tf, 0);
    rc = copy_in_sets(tf, s);
    rc = rc != KERR_OK ? rc : select_mask_of(sysarg(tf, 5), &mask);
    rc = rc != KERR_OK ? rc : wait_under_mask(scan_selects, s, sysarg(tf, 4), mask);
    if (rc >= 0 && copy_out_sets(tf, s) != KERR_OK) {
        rc = KERR_FAULT;
    }
    kfree(s);
    return rc;
}

/* `riscv_hwprobe` — the architecture's own feature query.
 *
 * A runtime asks which extensions the harts have, so that it can pick between
 * code paths. **The answer is the board's, as Linux gives it** (the U74:
 * rv64imafdc with Zba and Zbb, the string /proc/cpuinfo has). It was zero for
 * every key, "none of the optional extensions", on the thought that a
 * baseline path is always safe. It is not always *travelled*: Firefox's
 * compiler for JavaScript then took its paths for a processor with no bit
 * manipulation, which nobody runs any more, and scripts went wrong in ways
 * that looked like the page's fault (2026-12-25). Say what is there.
 *
 * A value array is pairs of {key, value}; a key this kernel does not know is
 * answered with key -1 and value 0, as the interface defines. */
#define HWPROBE_KEY_MVENDORID 0
#define HWPROBE_KEY_MARCHID 1
#define HWPROBE_KEY_MIMPID 2
#define HWPROBE_KEY_BASE_BEHAVIOR 3
#define HWPROBE_KEY_IMA_EXT_0 4
#define HWPROBE_KEY_CPUPERF_0 5
#define HWPROBE_BASE_BEHAVIOR_IMA 1u
#define HWPROBE_IMA_FD (1u << 0)
#define HWPROBE_IMA_C (1u << 1)
#define HWPROBE_EXT_ZBA (1u << 3)
#define HWPROBE_EXT_ZBB (1u << 4)
#define HWPROBE_MISALIGNED_EMULATED 1u /* the firmware does them, a trap each */
#define SBI_BASE_ID_OF_KEY_0 4 /* SBI base: mvendorid 4, marchid 5, mimpid 6 */

struct user_hwprobe {
    int64_t key;
    uint64_t value;
};

/* One key's value; false for a key this kernel does not know. */
static bool hwprobe_value(int64_t key, uint64_t *value) {
    switch (key) {
    case HWPROBE_KEY_MVENDORID:
    case HWPROBE_KEY_MARCHID:
    case HWPROBE_KEY_MIMPID: {
        struct sbi_ret r = sbi_call(SBI_EXT_BASE, SBI_BASE_ID_OF_KEY_0 + key, 0, 0, 0, 0);
        *value = r.error == 0 ? (uint64_t)r.value : 0;
        return true;
    }
    case HWPROBE_KEY_BASE_BEHAVIOR:
        *value = HWPROBE_BASE_BEHAVIOR_IMA;
        return true;
    case HWPROBE_KEY_IMA_EXT_0:
        *value = HWPROBE_IMA_FD | HWPROBE_IMA_C | HWPROBE_EXT_ZBA | HWPROBE_EXT_ZBB;
        return true;
    case HWPROBE_KEY_CPUPERF_0:
        *value = HWPROBE_MISALIGNED_EMULATED;
        return true;
    default:
        return false;
    }
}

static int64_t sys_riscv_hwprobe(struct trapframe *tf) {
    struct user_hwprobe *pairs = (struct user_hwprobe *)(uintptr_t)sysarg(tf, 0);
    uint64_t count = sysarg(tf, 1);
    if (count > 64u || !may_read(pairs, count * sizeof *pairs) ||
        !uspace_can_write((virt_t)(uintptr_t)pairs, (uint32_t)(count * sizeof *pairs))) {
        return KERR_FAULT;
    }
    for (uint64_t i = 0; i < count; i++) {
        pairs[i].value = 0;
        if (!hwprobe_value(pairs[i].key, &pairs[i].value)) {
            pairs[i].key = -1; /* "I do not know this one", told apart from a key whose value is 0 */
        }
    }
    return 0;
}

/* The longest a timespec is taken to mean, in seconds: 136 years. A larger
 * one (INT64_MAX is a common way to say "for ever") overflowed the
 * nanoseconds and became a wait of no time at all. */
#define TIMESPEC_MAX_SECONDS 0xffffffffll

int syscall_read_timespec(virt_t at, uint64_t *ns) {
    struct user_timespec ts;
    if (uspace_copy_in(&ts, at, sizeof ts) != KERR_OK) {
        return KERR_FAULT;
    }
    if (ts.sec < 0 || ts.nsec < 0 || ts.nsec >= 1000000000) {
        return KERR_INVAL;
    }
    ts.sec = ts.sec > TIMESPEC_MAX_SECONDS ? TIMESPEC_MAX_SECONDS : ts.sec;
    *ns = (uint64_t)ts.sec * 1000000000ull + (uint64_t)ts.nsec;
    return KERR_OK;
}

uint64_t syscall_absolute_deadline(bool realtime, uint64_t at) {
    uint64_t now = timer_ns();
    if (!realtime) {
        return at;
    }
    return at > wallclock_ns() ? now + (at - wallclock_ns()) : now;
}

static int64_t sys_sched_yield(struct trapframe *tf) {
    (void)tf;
    sched_yield_now();
    return 0;
}

/* ── signals ───────────────────────────────────────────────────────────────
 *
 * These were answered with "yes, fine" until now, which was the right
 * answer while nothing could be delivered: a runtime that is refused
 * `rt_sigaction` aborts during initialisation. Now that delivery works they
 * do what they say, and the one thing that must not be got wrong is the
 * **size argument**: `rt_sigaction` and `rt_sigprocmask` both take the size
 * of a signal set, and a caller passing 8 for a 64-bit set is agreeing about
 * the layout. Anything else is a disagreement, not a detail. */
#define SIGSET_BYTES 8u

static int64_t sys_rt_sigaction(struct trapframe *tf) {
    const struct user_sigaction *in = (const struct user_sigaction *)(uintptr_t)sysarg(tf, 1);
    struct user_sigaction *out = (struct user_sigaction *)(uintptr_t)sysarg(tf, 2);
    if (sysarg(tf, 3) != SIGSET_BYTES) {
        return KERR_INVAL;
    }
    if ((in != NULL && !may_read(in, sizeof *in)) ||
        (out != NULL && !may_write(out, sizeof *out))) {
        return KERR_FAULT;
    }
    return signal_action((uint32_t)sysarg(tf, 0), in, out);
}

static int64_t sys_rt_sigprocmask(struct trapframe *tf) {
    const uint64_t *set = (const uint64_t *)(uintptr_t)sysarg(tf, 1);
    uint64_t *old = (uint64_t *)(uintptr_t)sysarg(tf, 2);
    if (sysarg(tf, 3) != SIGSET_BYTES) {
        return KERR_INVAL;
    }
    if ((set != NULL && !may_read(set, SIGSET_BYTES)) ||
        (old != NULL && !may_write(old, SIGSET_BYTES))) {
        return KERR_FAULT;
    }
    return signal_mask((uint32_t)sysarg(tf, 0), set, old);
}

/* `rt_sigpending(set, size)`: what waits for the caller behind its mask. */
static int64_t sys_rt_sigpending(struct trapframe *tf) {
    uint64_t set = signal_pending_blocked();
    if (sysarg(tf, 1) > SIGSET_BYTES) {
        return KERR_INVAL;
    }
    return uspace_copy_out(sysarg(tf, 0), &set, (uint32_t)sysarg(tf, 1)) == KERR_OK ? 0 : KERR_FAULT;
}

/* `rt_sigsuspend(mask, size)`: sleeps under another mask until a handler has
 * to run. The old mask comes back after that handler, not before it, or the
 * signal it was waiting for would be blocked again. */
static int64_t sys_rt_sigsuspend(struct trapframe *tf) {
    static const uint8_t never = 0;
    uint64_t set = 0, old = 0;
    if (sysarg(tf, 1) != SIGSET_BYTES) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(&set, sysarg(tf, 0), sizeof set) != KERR_OK) {
        return KERR_FAULT;
    }
    (void)signal_mask(SIG_SETMASK, &set, &old);
    while (!sched_signal_pending()) {
        (void)sched_wait_on(&never, 0);
    }
    signal_restore_mask_later(old);
    return KERR_INTR;
}

/* `rt_sigtimedwait(set, info, timeout, size)`: takes a signal as a value. */
static int64_t sys_rt_sigtimedwait(struct trapframe *tf) {
    struct user_siginfo info = {0};
    uint64_t set = 0, wait_ns = 0, deadline = 0;
    if (sysarg(tf, 3) != SIGSET_BYTES) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(&set, sysarg(tf, 0), sizeof set) != KERR_OK) {
        return KERR_FAULT;
    }
    if (sysarg(tf, 2) != 0) {
        int rc = syscall_read_timespec(sysarg(tf, 2), &wait_ns);
        if (rc != KERR_OK) {
            return rc;
        }
        deadline = timer_ns() + wait_ns;
    }
    int signo = signal_wait(set, deadline, &info);
    if (signo > 0 && sysarg(tf, 1) != 0 &&
        uspace_copy_out(sysarg(tf, 1), &info, sizeof info) != KERR_OK) {
        return KERR_FAULT;
    }
    return signo;
}

static int64_t sys_sigaltstack(struct trapframe *tf) {
    const struct user_sigaltstack *in =
        (const struct user_sigaltstack *)(uintptr_t)sysarg(tf, 0);
    struct user_sigaltstack *out = (struct user_sigaltstack *)(uintptr_t)sysarg(tf, 1);
    if ((in != NULL && !may_read(in, sizeof *in)) ||
        (out != NULL && !may_write(out, sizeof *out))) {
        return KERR_FAULT;
    }
    return signal_altstack_at(tf->x[2], in, out);
}

/* Returning from a handler. It restores the whole register set, so there is
 * no result to report — and the dispatcher must **not** step `sepc` past the
 * `ecall` afterwards, because `sepc` is now the interrupted instruction's,
 * not this call's. That is what `SYSCALL_NO_STEP` is for. */
static int64_t sys_rt_sigreturn(struct trapframe *tf) {
    (void)signal_return(tf);
    return (int64_t)tf->x[10]; /* a0 as restored: the interrupted value */
}

static const struct syscall_entry table[] = {
    {SYS_EXIT_GROUP, "exit_group", sys_exit},
    {SYS_BRK, "brk", sys_brk},
    {SYS_MMAP, "mmap", sys_mmap},
    {SYS_MUNMAP, "munmap", sys_munmap},
    {SYS_MREMAP, "mremap", sys_mremap},
    {SYS_MPROTECT, "mprotect", sys_mprotect},
    {SYS_MADVISE, "madvise", sys_madvise},
    {227u, "msync", sys_msync},
    {SYS_GETPID, "getpid", sys_getpid},
    {SYS_GETTID, "gettid", sys_gettid},
    {SYS_SET_ROBUST_LIST, "set_robust_list", sys_ok},
    {SYS_SIGALTSTACK, "sigaltstack", sys_sigaltstack},
    {SYS_RT_SIGACTION, "rt_sigaction", sys_rt_sigaction},
    {SYS_RT_SIGPROCMASK, "rt_sigprocmask", sys_rt_sigprocmask},
    {SYS_RT_SIGRETURN, "rt_sigreturn", sys_rt_sigreturn},
    {133u, "rt_sigsuspend", sys_rt_sigsuspend},
    {136u, "rt_sigpending", sys_rt_sigpending},
    {259u, "riscv_flush_icache", sys_riscv_flush_icache},
    {137u, "rt_sigtimedwait", sys_rt_sigtimedwait},
    {29u, "ioctl", sys_ioctl},
    {SYS_SCHED_YIELD, "sched_yield", sys_sched_yield},
    {SYS_EPOLL_CREATE1, "epoll_create1", sys_epoll_create1},
    {SYS_EPOLL_CTL, "epoll_ctl", sys_epoll_ctl},
    {SYS_EPOLL_PWAIT, "epoll_pwait", sys_epoll_pwait},
    {73u, "ppoll", sys_ppoll},
    {72u, "pselect6", sys_pselect6},
    {SYS_EVENTFD2, "eventfd2", sys_eventfd2},
    {SYS_MEMFD_CREATE, "memfd_create", sys_memfd_create},
    {SYS_OPENAT, "openat", sys_openat},
    {161u, "sethostname", sys_sethostname},
    {61u, "getdents64", sys_getdents64},
    {34u, "mkdirat", sys_mkdirat},
    {35u, "unlinkat", sys_unlinkat},
    {36u, "symlinkat", sys_symlinkat},
    {37u, "linkat", sys_linkat},
    {78u, "readlinkat", sys_readlinkat},
    {276u, "renameat2", sys_renameat2},
    {52u, "fchmod", sys_fchmod},
    {50u, "fchdir", sys_fchdir},
    {55u, "fchown", sys_fchown},
    {53u, "fchmodat", sys_fchmodat},
    {62u, "lseek", sys_lseek},
    {43u, "statfs", sys_statfs},
    {44u, "fstatfs", sys_fstatfs},
    {45u, "truncate", sys_truncate},
    {49u, "chdir", sys_chdir},
    {17u, "getcwd", sys_getcwd},
    {46u, "ftruncate", sys_ftruncate},
    {47u, "fallocate", sys_fallocate},
    {166u, "umask", sys_umask},
    {81u, "sync", sys_sync},
    {82u, "fsync", sys_fsync},
    {267u, "syncfs", sys_syncfs},
    {83u, "fdatasync", sys_fsync},
    {54u, "fchownat", sys_fchownat},
    {SYS_RISCV_HWPROBE, "riscv_hwprobe", sys_riscv_hwprobe},
    {40u, "mount", sys_mount},
    {39u, "umount2", sys_umount2},
    {SYS_RSEQ, "rseq", sys_ok},
    {SYS_SPLICE, "splice", sys_splice_unsupported},
    {SYS_TEE, "tee", sys_splice_unsupported},
    {0, NULL, NULL},
};

/* Complains about a number once. The log line is the point of the whole
 * table: it names what to implement next, which is how the ARM kernel was
 * brought up to running Go one line at a time. */
static void complain_once(uint64_t nr) {
    uint64_t word = nr / 64u, bit = 1ull << (nr % 64u);
    refused++;
    if (nr >= 512u || (complained[word] & bit) != 0) {
        return;
    }
    complained[word] |= bit;
    kprintf("syscall: %llu is not implemented\n", (unsigned long long)nr);
}

/* Every domain's table, searched in turn. The core one first because it
 * holds what every program uses. */
/* The entry for a number, or NULL. */
/* Every domain's table, in the order a number is looked for. */
static const struct syscall_entry *const domains[] = {
    table,          sys_io_table,   sys_stat_table,   sys_socket_table,
    sys_proc_table, sys_priv_table, sys_thread_table, sys_time_table,
    sys_info_table, sys_sched_table,
};

/* The entry of each number, found once. A call used to search the tables in
 * turn, so its price was its place in them: the clock, asked for more than
 * anything else, had become the last of some 150 entries. */
static const struct syscall_entry *entries[SYSCALL_COUNTED];

static void index_the_tables(void) {
    for (uint32_t i = 0; i < sizeof domains / sizeof domains[0]; i++) {
        for (const struct syscall_entry *e = domains[i]; e->call != NULL; e++) {
            if (e->nr < SYSCALL_COUNTED && entries[e->nr] == NULL) {
                entries[e->nr] = e;
            }
        }
    }
}

static const struct syscall_entry *entry_of(uint64_t nr) {
    if (entries[SYS_WRITE] == NULL) {
        index_the_tables(); /* the first call of the boot, under the kernel lock */
    }
    return nr < SYSCALL_COUNTED ? entries[nr] : NULL;
}

/* The name of a number, for the trace and for the complaint. */
static const char *name_of(uint64_t nr) {
    const struct syscall_entry *e = entry_of(nr);
    return e == NULL ? "?" : e->name;
}

static uint64_t calls_by_nr[SYSCALL_COUNTED];

uint64_t syscall_calls_of(uint64_t nr) {
    return nr < SYSCALL_COUNTED ? calls_by_nr[nr] : 0u;
}

const char *syscall_name(uint64_t nr) {
    return name_of(nr);
}

/* Whether the dispatcher should step `sepc` past the `ecall` afterwards.
 *
 * Everything does, except `rt_sigreturn`: it has replaced `sepc` with the
 * interrupted instruction's address, and adding 4 to that would skip an
 * instruction of the program every time a handler returned — a corruption
 * that only shows up as the program behaving slightly wrongly later. */
bool syscall_steps_over_ecall(const struct trapframe *tf) {
    /* **Two calls set `sepc` themselves, and stepping over either destroys
     * what they set.**
     *
     * `rt_sigreturn` replaces the whole register set, which is why this
     * question is asked before the dispatch rather than after.
     *
     * `execve` is the other, and it was missing — which is the bug this
     * comment exists for. A successful `execve` sets `sepc` to the new
     * program's entry point; adding four afterwards starts that program
     * **one instruction late**. Every exec'd program on this kernel has
     * been skipping its first instruction.
     *
     * It is invisible in almost every way one would look. The address
     * space is correct, the stack is correct, `argc` and `argv` are
     * correct, the entry *recorded* is correct — and the program simply
     * does the wrong thing, differently for each program. A freestanding
     * six-instruction test that skipped `li a0, 1` wrote to descriptor zero
     * and printed nothing; a Go binary that skipped the instruction loading
     * `argc` reached `runtime.sysargs` with a null `argv` and faulted at a
     * fixed address inside a function it had no reason to be in. Eight
     * other mechanisms were proposed and refuted before an instruction
     * placed at the entry, whose failure named itself, showed the fault one
     * word past where it was written.
     *
     * A failed `execve` must still step: the program carries on after a
     * refused call, and its `ecall` has to be left behind. This is asked
     * before the call, so the number is all there is to go on; the trap
     * path steps a refused exec afterwards, by seeing `sepc` unmoved
     * (`exec_refused` in uspace.c). */
    return tf->x[17] != SYS_RT_SIGRETURN && tf->x[17] != SYS_EXECVE;
}

static bool run_call(struct trapframe *tf) {
    uint64_t nr = tf->x[17]; /* a7 */
    bool tracing = traced();
    trap_cost_point(6);
    calls++;
    calls_by_nr[nr < SYSCALL_COUNTED ? nr : 0u]++;
    /* **Which call is holding the lock.** The trap path tags the cause, which
     * for every syscall is the same number; the number of the call is what
     * says *which* critical section ran long. Offset so that a tag can never
     * be confused with a trap cause, which is a small number too. */
    klock_tag(KLOCK_TAG_SYSCALL + nr);
    /* **A thread its process's exit has ended runs no more calls.** It may
     * have been spinning for the kernel lock at the moment `exit_group`
     * marked it; once the exit lets the lock go to wait for it, the call it
     * came in with would otherwise run — and a `clone` then made a thread in
     * a dying process that nothing marked and nothing waited for, resumed
     * later into freed page tables: `KLOCK STUCK`, the holder a zombie's
     * thread (2026-12-16 load test, docs/STABILITY.md K15). Nothing is held
     * here, so it leaves at once, as Linux's pending fatal signal does. */
    trap_cost_point(7);
    if (sched_current_is_ended()) { /* asked without the scheduler's lock: nearly every call's thread is not */
        sched_leave_if_ended();
    }
    trap_cost_point(8);
    if (tracing) {
        trace_budget--;
        kprintf("call: %llu us tid %llu %s(%llu) %llx %llx %llx\n",
                (unsigned long long)(timer_ns() / 1000u),
                (unsigned long long)sched_current_tid(), name_of(nr), (unsigned long long)nr,
                (unsigned long long)sysarg(tf, 0), (unsigned long long)sysarg(tf, 1),
                (unsigned long long)sysarg(tf, 2));
    }
    /* **The filter, before the call and before the table lookup.**
     *
     * Before the call for the obvious reason. Before the *lookup* for a
     * less obvious one: a filter must be able to deny a syscall this kernel
     * has never heard of, because a sandbox is written against Linux's
     * numbering and the calls it most wants to refuse are the ones a small
     * kernel has not implemented. Checking after the lookup would let every
     * unimplemented number past the filter — and "unimplemented today" is
     * not a promise about tomorrow. */
    {
        uint32_t action = seccomp_action(tf, nr);
        if (action != SECCOMP_RET_ALLOW && seccomp_apply(tf, nr, action)) {
            return true;
        }
    }
    trap_cost_point(9);
    {
        const struct syscall_entry *e = entry_of(nr);
        trap_cost_point(10);
        if (e != NULL) {
            /* The arguments are copied **before** the call, because `a0` is
             * both the first argument and the result: printing it afterwards
             * shows the return value where the argument should be, and reads
             * as a program passing nonsense. That cost an hour of suspecting
             * the wrong thing. */
            uint64_t a0 = sysarg(tf, 0), a1 = sysarg(tf, 1), a2 = sysarg(tf, 2);
            uint64_t a3 = sysarg(tf, 3);
            tf->x[10] = (uint64_t)e->call(tf);
            trap_cost_point(11);
            if (tracing) {
                kprintf("call:   -> %lld\n", (long long)(int64_t)tf->x[10]);
            }
            if (tracing_errors && (int64_t)tf->x[10] < 0 &&
                !(tracing_errors_briefly && expected_failure(nr, (int64_t)tf->x[10]))) {
                /* The pid as well as the thread, because "this descriptor
                 * is not open" and "this is the wrong process's table" look
                 * identical from a thread id alone. */
                if (!tracing_errors_briefly) {
                    /* What the kernel thinks the caller's descriptor table
                     * is. "This descriptor is not open" and "this is the
                     * wrong table" are the same symptom, and only the
                     * contents tell them apart. */
                    const struct uproc *who = uspace_current();
                    kprintf("fail:   proc %p, fds 0..3 = %p %p %p %p\n", (const void *)who,
                            (const void *)(who != NULL ? who->fds[0] : NULL),
                            (const void *)(who != NULL ? who->fds[1] : NULL),
                            (const void *)(who != NULL ? who->fds[2] : NULL),
                            (const void *)(who != NULL ? who->fds[3] : NULL));
                }
                kprintf("fail: pid %u tid %llu %s(%llu) %llx %llx %llx %llx -> %lld\n",
                        uspace_current() != NULL ? uspace_current()->pid : 0u,
                        (unsigned long long)sched_current_tid(), e->name, (unsigned long long)nr,
                        (unsigned long long)a0, (unsigned long long)a1, (unsigned long long)a2,
                        (unsigned long long)a3, (long long)(int64_t)tf->x[10]);
            }
            return true;
        }
    }
    complain_once(nr);
    tf->x[10] = (uint64_t)(int64_t)KERR_NOSYS;
    return true;
}

/* Time in each call, entry to return: on the CPU with the lock, and asleep
 * for those that wait (`epoll_pwait`, `futex`, `nanosleep`). */
static struct {
    uint64_t ns, max_ns;
    uint64_t cycles, counted; /* of the calls that ended on the hart they began on within a second: the work, mostly */
} time_by_nr[SYSCALL_COUNTED];

static inline uint64_t call_cycles_now(void) {
    uint64_t c;
    __asm__ volatile("rdcycle %0" : "=r"(c));
    return c;
}

/* **The calls are counted always and timed when asked** (2027-01-02): two clock readings and two of the
 * cycle counter were 110 cycles of every call's 2,300. `echo 1 > /proc/syscalls` times them from then on
 * (`echo 0` stops); `minikern.cpuwhy` switches it on, since it prints them. */
static bool timing_calls;

int32_t syscall_times_write(const char *text, uint32_t n) {
    timing_calls = n != 0u && text[0] != '0';
    return (int32_t)n;
}

static void count_the_cycles(uint64_t nr, uint32_t hart, uint64_t since) {
    uint64_t took = call_cycles_now() - since;
    nr = nr < SYSCALL_COUNTED ? nr : 0u;
    if (hart == smp_hart_index() && took < 1500000000ull) {
        time_by_nr[nr].cycles += took;
        time_by_nr[nr].counted++;
    }
}

static void time_the_call(uint64_t nr, uint64_t ns) {
    nr = nr < SYSCALL_COUNTED ? nr : 0u;
    time_by_nr[nr].ns += ns;
    time_by_nr[nr].max_ns = ns > time_by_nr[nr].max_ns ? ns : time_by_nr[nr].max_ns;
}

/* An address-space call that has returned, into the log a fault is later set
 * beside (core/spacelog.h). `call` holds its arguments as they were. */
static void note_space_call(struct spacelog_entry *call, const struct trapframe *tf) {
    const struct uproc *me = uspace_current();
    if (me == NULL) {
        return;
    }
    call->pid = me->pid, call->tid = sched_current_tid();
    call->result = (int64_t)tf->x[10];
    spacelog_note(call);
}

#define SPACE_KINDS_SHOWN 48u

uint32_t syscall_space_file(char *out, uint32_t room) {
    static struct spacelog_count kinds[SPACE_KINDS_SHOWN];
    uint32_t n = spacelog_counts(kinds, SPACE_KINDS_SHOWN);
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "# of the last %u address-space calls: times pid call bytes\n",
                                          SPACELOG_ENTRIES);
    for (uint32_t i = 0; i < n && at < room; i++) {
        size_t wrote = kfmt_snprintf(out + at, room - at, "%u %u %s %llu%s\n", kinds[i].times, kinds[i].pid,
                                     spacelog_name(kinds[i].nr), (unsigned long long)kinds[i].bytes,
                                     kinds[i].of_a_file ? " of-a-file" : "");
        at += wrote < room - at ? (uint32_t)wrote : room - at;
    }
    return at;
}

bool syscall_dispatch(struct trapframe *tf) {
    uint64_t nr = tf->x[17], from = timer_ns_recent(); /* read at the trap's entry a moment ago: a statistic's start */
    struct spacelog_entry call = {.nr = (uint32_t)nr, .at = tf->x[10], .bytes = tf->x[11], .more = tf->x[12],
                                  .fd = (tf->x[13] & MAP_ANONYMOUS) != 0 ? -1 : (int32_t)tf->x[14]};
    bool mine;
    uint32_t hart = smp_hart_index();
    uint64_t since = timing_calls ? call_cycles_now() : 0u;
    trap_cost_point(5);
    mine = run_call(tf);
    if (timing_calls) {
        count_the_cycles(nr, hart, since);
    }
    trap_cost_point(12);
    if (spacelog_keeps(nr)) {
        note_space_call(&call, tf);
    }
    trap_cost_point(13);
    KCOST_VOID(KCOST_FILES_DONE, fd_done());
    trap_cost_point(14);
    if (timing_calls) {
        time_the_call(nr, timer_ns() - from);
    }
    trap_cost_point(15);
    return mine;
}

uint32_t syscall_times_file(char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "# call count total_us max_us cycles_each_on_one_hart%s\n",
                                          timing_calls ? "" : " (times off: echo 1 > /proc/syscalls)");
    for (uint32_t nr = 0; nr < SYSCALL_COUNTED && at < room; nr++) {
        if (calls_by_nr[nr] == 0u) {
            continue;
        }
        size_t n = kfmt_snprintf(out + at, room - at, "%s %llu %llu %llu %llu\n", name_of(nr),
                                 (unsigned long long)calls_by_nr[nr], (unsigned long long)(time_by_nr[nr].ns / 1000u),
                                 (unsigned long long)(time_by_nr[nr].max_ns / 1000u),
                                 (unsigned long long)(time_by_nr[nr].counted != 0u ? time_by_nr[nr].cycles / time_by_nr[nr].counted : 0u));
        at += n < room - at ? (uint32_t)n : room - at;
    }
    return at;
}

uint64_t syscall_count(void) {
    return calls;
}

int syscall_resolve_for_test(const char *given, uint32_t *mode, uint64_t *size, uint32_t *nlink) {
    char path[OPEN_MAX_PATH];
    uint32_t n = 0;
    while (given[n] != '\0') {
        if (n + 1u >= sizeof path) {
            return KERR_NAMETOOLONG;
        }
        path[n] = given[n];
        n++;
    }
    path[n] = '\0';
    if (path[0] != '/') {
        int rc = join_onto_cwd(path);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    return xfsmount_stat_full(path, mode, size, nlink);
}
