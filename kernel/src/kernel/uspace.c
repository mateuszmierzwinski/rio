#include "kernel/kcost.h"
#include "kernel/vdso.h"
#include "kernel/uspace.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/trap.h"
#include "core/console.h"
#include "core/elf.h"
#include "core/access.h"
#include "core/area.h"
#include "core/errno.h"
#include "core/sigrules.h"
#include "core/spacelog.h"
#include "core/ustack.h"
#include "kernel/mem.h"
#include "kernel/random.h"
#include "kernel/fdobjects.h"
#include "kernel/filecache.h"
#include "kernel/file.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/spinlock.h"
#include "kernel/klock.h"
#include "kernel/sched.h"
#include "kernel/swap.h"
#include "arch/riscv/sigframe.h"
#include "kernel/signal.h"
#include "kernel/syscall.h"
#include "core/reclock.h"

static uint32_t uspace_reclaim_pages(struct uproc *p, uint32_t want); /* below; used before it */

static int uspace_build_elf_args(struct uproc *p, const struct exec_files *files, const char *path, const struct exec_vectors *v); /* below; used before it */

static bool uspace_break_cow(struct uproc *me, virt_t va); /* below; used before it */

/* Mappings the address-space record could not hold. Any value but zero means
 * placement may hand out an address that is already in use. */
static uint32_t unrecorded_regions;

/* Pages backed on first touch rather than at `mmap`. The measure of whether
 * demand paging is doing anything: zero means every mapping is still being
 * backed up front. */
static uint64_t demand_pages;

/* Defined further down, next to the rest of the mapping machinery: the
 * fault handler is above it because the trap path is read first. */
static int back_one_page(struct uproc *p, virt_t va, uint32_t prot);
static int back_for_region(struct uproc *p, const struct vma *r, virt_t va);
static int back_for_region_traced(struct uproc *p, const struct vma *r, virt_t base, virt_t page);
/* Pages out if free memory is below the watermark. Declared here because
 * the fault handler is the only caller and sits above the swap code. */
static void reclaim_if_short(struct uproc *p);

/* How many more faults to narrate, for a test that needs to see them. Set
 * by `uspace_trace_faults`; counts itself down so a run cannot be drowned. */
static uint32_t fault_trace;
static bool demand_was_a_file; /* the fault back_on_demand just served was on a file's page */
static int drop_pages(struct uproc *p, virt_t at, uint64_t bytes);
static int drop_pages_counted(struct uproc *p, virt_t at, uint64_t bytes, uint64_t *dropped);
static void published_removal(const struct uproc *p);
/* The signal a fault raises, and its `si_code`. */
struct fault_signal {
    uint32_t signo;
    int32_t code;
};
static bool past_the_file(const struct vma *r, virt_t page);
static void free_the_unwanted(void);
static uint64_t freed_frames; /* defined with its reader, below */
static void record_stack(struct uproc *p);
static virt_t vdso_at(const struct uproc *p);
static void drop_every_file(struct uproc *p);
static const struct vma_set *regions_of(const struct uproc *p);
static bool is_exec_scratch(const struct uproc *p);
static void published_addition(void);

/* The generic Linux syscall numbers, which is the set RISC-V uses — and the
 * modern one: there is no `mmap2`, no `_llseek`, no `stat64`, no
 * `*_time64` duplicate of anything. The architecture this migrated from
 * implemented all of those as separate entry points. */
#define SYS_WRITE 64u
#define SYS_EXIT 93u
#define SYS_EXIT_GROUP 94u

/* sstatus bits for the way into user mode. */
#define SSTATUS_SPP (1ull << 8)   /* 0 = return to user */
#define SSTATUS_SPIE (1ull << 5)  /* interrupts enabled after sret */
#define SSTATUS_SUM (1ull << 18)  /* the kernel may read user memory */

static uint64_t prot_bits(uint32_t prot);

/* The process table. Static because a process is too big for a stack — the
 * frame-size guard said so the first time one was put there — and because a
 * process must outlive whatever created it. */
static struct uproc procs[PROC_MAX];
static uint32_t pids[PROC_MAX]; /* each slot's pid, 0 for a free one: what a lookup reads */
static uint32_t processes_created;

static struct uproc *running;
static struct uproc *building;
static int64_t exit_status;
static bool exited;
static uint64_t kernel_satp_saved;
static uint64_t calls_at_start;
static uint64_t stale_faults;

/* Faults this core raised only so that software would set `PTE_A`. A
 * non-zero count is the measurement that says the U74 does not update the
 * bit itself — the thing this project had assumed the other way round. */
static uint64_t accessed_faults;

uint64_t uspace_accessed_faults(void) {
    return accessed_faults;
}

/* The pair in arch/riscv/uspace_entry.S. `uspace_leave` does not return to
 * its caller: control reappears wherever `uspace_enter` was called from. */
void uspace_enter(virt_t entry, virt_t user_sp, uint64_t *context);
void uspace_leave(uint64_t *context);

/* Table memory for a process, from the frame allocator. The kernel's own
 * map used a bump arena because it never goes away; a process's does. */
static int proc_alloc(void *self, void **virt, phys_t *phys) {
    phys_t page = 0;
    int rc;
    (void)self;
    rc = mem_alloc_pages(1, 1, &page);
    if (rc != KERR_OK) {
        return rc;
    }
    *virt = mmu_phys_to_virt(page);
    for (uint32_t i = 0; i < PAGE_SIZE; i++) {
        ((volatile uint8_t *)*virt)[i] = 0;
    }
    *phys = page;
    return KERR_OK;
}

/* A frame's bytes, through the direct map. **Never the physical address as
 * a pointer**: that is the identity alias, which a process's table does not
 * have (step C) — the conversion is made once per call, outside the loops
 * that use it, because a conversion per byte made zeroing 2 MiB look like a
 * hang. */
static volatile uint8_t *frame_at(phys_t at) {
    return (volatile uint8_t *)mmu_phys_to_virt(at);
}

/* Whether a span can be moved a word at a time. */
static bool word_aligned(uintptr_t a, uintptr_t b, uint64_t bytes) {
    return ((a | b | bytes) & 7u) == 0u;
}

/* **A word at a time**, not a byte: zeroing a 2 MiB page byte by byte was
 * the longest kernel-lock hold left in a Go run (~4.9 ms, a transparent huge
 * page's first store). `volatile` keeps the compiler from turning the loop
 * into a call to this kernel's byte-wise `memset`. */
static void zero_frames(phys_t at, uint64_t bytes) {
    volatile uint8_t *to = frame_at(at);
    if (!word_aligned((uintptr_t)to, 0u, bytes)) {
        for (uint64_t i = 0; i < bytes; i++) {
            to[i] = 0;
        }
        return;
    }
    for (uint64_t i = 0; i < bytes / 8u; i++) {
        ((volatile uint64_t *)to)[i] = 0;
    }
}

static void copy_to_frames(phys_t at, const volatile uint8_t *from, uint64_t bytes) {
    volatile uint8_t *to = frame_at(at);
    if (!word_aligned((uintptr_t)to, (uintptr_t)from, bytes)) {
        for (uint64_t i = 0; i < bytes; i++) {
            to[i] = from[i];
        }
        return;
    }
    for (uint64_t i = 0; i < bytes / 8u; i++) {
        ((volatile uint64_t *)to)[i] = ((const volatile uint64_t *)from)[i];
    }
}

static void proc_free(void *self, void *virt) {
    (void)self;
    (void)mem_free_pages(mmu_virt_to_phys(virt), 1);
}

static void *proc_to_virt(void *self, phys_t phys) {
    (void)self;
    return mmu_phys_to_virt(phys);
}

/* Whether a process's table also carries the kernel's low half (`minikern.lowmap`). */
static bool share_low_half;

void uspace_set_low_mappings(bool on) {
    share_low_half = on;
}

/* The first root entry a process borrows from the kernel. */
static uint32_t first_shared_entry(void) {
    return share_low_half ? 0u : PT_ENTRIES / 2u;
}

/* Shares the kernel's mappings into a process's table.
 *
 * Every one of them, because a trap does not change translation: when a
 * process enters the kernel the *process's* `satp` is still loaded, so the
 * handler's code, its stack and **the console's registers** all have to be
 * addressable from there. A process's own pages carry `PTE_U` and the
 * kernel's do not, so sharing them costs no isolation — user mode cannot
 * reach a page that is not marked user-reachable.
 *
 * Copying the top-level entries alone is *not* enough, and finding that out
 * was instructive. An Sv39 root entry covers 1 GiB; the kernel's device
 * registers sit low — the console's at `0x10000000` — and so does a
 * process's text at `0x10000`. They collide in root entry 0, so copying
 * only where the process's entry was empty silently dropped the console
 * from the process's address space. The first `write` syscall then faulted
 * inside the kernel while printing, and the fault handler faulted while
 * reporting that, until the stack ran off the end — a hang with no output
 * at all.
 *
 * So a collision is resolved one level down: the process keeps its own
 * level-1 table and the kernel's entries are copied into the gaps. A
 * collision deeper than that cannot be resolved this way and is refused
 * rather than papered over.
 *
 * **Only the top half, now that the kernel runs there (step C).** The kernel
 * above the sign-extension hole and user space below it cannot share a root
 * entry, so sharing is copying 256 entries that never collide, and the
 * kernel's identity map of RAM is no longer reachable from a process's
 * table at all — a physical address used as a pointer now faults instead of
 * working by accident (`mmu_identity_conversions` counts the ones that
 * would). `minikern.lowmap` shares the low half too, as before: the control,
 * and the only path on which the collision handling below still runs. */
static int share_kernel_mappings(struct pgtable *pt) {
    const struct pgtable *kernel = mmu_kernel_table();
    for (uint32_t i = first_shared_entry(); i < PT_ENTRIES; i++) {
        uint64_t theirs = kernel->root[i];
        if (theirs == 0) {
            continue;
        }
        if (pt->root[i] == 0) {
            /* **Shared whole, which is a known hazard rather than a
             * decision.** `pgtable_map` walks to whatever table the root
             * entry names and has no idea it belongs to the kernel, so a
             * page mapped into such a gigapage afterwards — by demand
             * paging, say — is written into the kernel's own level-1 table.
             * That is how a device window's entry gets displaced and the
             * thermal sampler faults on the housekeeping beat.
             *
             * Giving the process its own copy instead was tried and
             * regressed the board from green: the embedded program stopped
             * running at all. See docs/ROADMAP.md. */
            pt->root[i] = theirs;
            pgtable_mark_borrowed(pt, i);
            continue;
        }
        /* A collision. Both must be tables for this to be resolvable: a
         * gigapage on either side covers the other's mappings entirely. */
        if ((theirs & (PTE_R | PTE_W | PTE_X)) != 0 ||
            (pt->root[i] & (PTE_R | PTE_W | PTE_X)) != 0) {
            return KERR_EXIST;
        }
        {
            const uint64_t *kernel_l1 = kernel->mem.to_virt(kernel->mem.self, pte_phys_of(theirs));
            uint64_t *ours_l1 = pt->mem.to_virt(pt->mem.self, pte_phys_of(pt->root[i]));
            for (uint32_t j = 0; j < PT_ENTRIES; j++) {
                if (kernel_l1[j] != 0 && ours_l1[j] == 0) {
                    ours_l1[j] = kernel_l1[j];
                } else if (kernel_l1[j] != 0 && ours_l1[j] != 0) {
                    return KERR_EXIST; /* a 2 MiB collision: not resolvable here */
                }
            }
        }
    }
    return KERR_OK;
}

/* Forward-declared: its definition sits with the randomisation it belongs
 * to, below, and both address-space builders are above. */
static void choose_layout(struct uproc *p);
static uint64_t slide(uint32_t limit_pages);

int uspace_build(struct uproc *p, const void *program, uint32_t bytes) {
    choose_layout(p);
    struct pt_mem mem = {.alloc = proc_alloc, .free = proc_free, .to_virt = proc_to_virt};
    phys_t text = 0, stack = 0;
    int rc;
    if (bytes > PAGE_SIZE) {
        return KERR_INVAL; /* one page of program is all this builds */
    }
    rc = pgtable_create(&p->pt, &mem);
    rc = rc != KERR_OK ? rc : mem_alloc_user_pages(1, 1, &text);
    rc = rc != KERR_OK ? rc : mem_alloc_user_pages(USER_STACK_PAGES, 1, &stack);
    if (rc != KERR_OK) {
        return rc;
    }
    copy_to_frames(text, (const uint8_t *)program, bytes);
    /* Read, write and execute for the program's page: this is one page of
     * hand-written instructions with no data section, and splitting it would
     * need an ELF to say where the split is. */
    rc = pgtable_map(&p->pt, USER_TEXT, text, PAGE_SIZE, PT_PROT_RWX | PT_PROT_USER);
    /* **And recorded, not only mapped.**
     *
     * The address-space record has to include everything in the address
     * space — the rule this file already states, and the third thing to be
     * caught breaking it. `give_address_space` walks the record and nothing
     * else, so a page that is mapped and unrecorded is a page a forked
     * child does not get: the child of an embedded program resumed with no
     * text at all and took an instruction page fault at its own entry.
     *
     * The ELF path records its segments (see `add_load`), which is why a
     * real program forks correctly and only these hand-written ones did
     * not. Placement reads the same record, so an unrecorded text page is
     * also an address `mmap` believes is free. */
    if (rc == KERR_OK &&
        vma_insert(&p->vmas, USER_TEXT, USER_TEXT + PAGE_SIZE,
                   PROT_READ | PROT_WRITE | PROT_EXEC, 0) != KERR_OK) {
        unrecorded_regions++;
    }
    for (uint32_t i = 0; rc == KERR_OK && i < USER_STACK_PAGES; i++) {
        rc = pgtable_map(&p->pt, p->stack_top - (uint64_t)(i + 1u) * PAGE_SIZE,
                         stack + (uint64_t)i * PAGE_SIZE, PAGE_SIZE, PT_PROT_RW | PT_PROT_USER);
    }
    /* **And the stack recorded too** — the same rule as the text page above,
     * missed on the same path, and this one was live. Nothing recorded it
     * here, so the 64 pages the program was running on were addresses
     * `mmap` believed were free: the first mapping an embedded program asked
     * for was placed on **the top eight pages of its own stack**, and
     * `uspace_map` drops the pages of the range before it records it,
     * so the stack under the running program was handed back to the
     * allocator. It was found by this section's `mremap` test, which is the
     * first embedded program to both use its stack and call `mmap`; before
     * it, every program did one or the other. The ELF path calls
     * `record_fixed_regions`, which is why real programs were safe.
     *
     * Fourth instance of the rule, and the pattern is now unmistakable: it
     * breaks once per *path* that builds an address space, because each one
     * maps something the others do not. */
    record_stack(p);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = share_kernel_mappings(&p->pt);
    if (rc != KERR_OK) {
        kprintf("uspace: the kernel's map and the process's collide; cannot share\n");
        return rc;
    }
    p->entry = USER_TEXT;
    /* **A heap for a hand-written program too.** `brk` was left at zero
     * here, so `brk(0)` returned 0 and these programs had no usable heap at
     * all — which the address-randomisation test found by asking for one.
     * The ELF path derives the break from the image's last segment; there
     * is one page of text here, so it is that page's end, randomised like
     * everything else. */
    p->brk = USER_TEXT + PAGE_SIZE + slide(ASLR_BRK_PAGES);
    p->brk_floor = p->brk;
    p->mmap_next = p->mmap_floor;
    p->built = true;
    return KERR_OK;
}

/* Undoes exactly what `share_kernel_mappings` did, at both levels.
 *
 * This is the mirror image of the sharing, and it has to be, because
 * destroying a process walks its tables and frees every page it finds — so
 * any entry the kernel owns must be gone from the process's tables before
 * the walk starts, or **the kernel's own page tables are handed back to the
 * allocator**.
 *
 * The root level is easy: an entry equal to the kernel's is the kernel's.
 * The level below is the one that was missed. A collision at the root gives
 * the process its *own* level-1 table with the kernel's level-1 entries
 * copied into it — and those entries point at the kernel's level-2 tables.
 * The root entry is not equal to the kernel's (it is the process's own
 * table), so clearing by comparison at the root alone left them in place,
 * and the walk descended through them and freed the kernel's second level.
 *
 * What that looked like: nothing at all, for one process. The freed pages
 * were still mapped and still intact, so the machine carried on. The next
 * process's kernel stack was then allocated out of them and written over —
 * and the kernel's own mappings changed underneath it, so loading that
 * process's `satp` faulted at an address with no console behind it and the
 * machine stopped with no output. One process never showed it; the SMP work
 * added the allocation that landed on it.
 *
 * It disappears when the kernel moves to the top half, where the two halves
 * cannot collide and there is nothing to share.
 */
static void unshare_kernel_mappings(struct pgtable *pt) {
    const struct pgtable *kernel = mmu_kernel_table();
    for (uint32_t i = first_shared_entry(); i < PT_ENTRIES; i++) {
        uint64_t *ours_l1;
        const uint64_t *kernel_l1;
        if (pt->root[i] == 0 || kernel->root[i] == 0) {
            continue;
        }
        if (pt->root[i] == kernel->root[i]) {
            pt->root[i] = 0; /* shared whole: not ours to free */
            continue;
        }
        /* A resolved collision: our table, carrying copies of the kernel's
         * entries. Clear each copy, leaving only what this process owns. */
        if ((kernel->root[i] & (PTE_R | PTE_W | PTE_X)) != 0) {
            continue; /* a kernel gigapage: never shared into a collision */
        }
        kernel_l1 = kernel->mem.to_virt(kernel->mem.self, pte_phys_of(kernel->root[i]));
        ours_l1 = pt->mem.to_virt(pt->mem.self, pte_phys_of(pt->root[i]));
        for (uint32_t j = 0; j < PT_ENTRIES; j++) {
            if (kernel_l1[j] != 0 && ours_l1[j] == kernel_l1[j]) {
                ours_l1[j] = 0;
            }
        }
    }
}

/* Gives back every swap slot this address space still holds.
 *
 * A process that ends with pages out leaks them otherwise: the slots stay
 * taken and the file fills with pages whose owner is gone. The table holds
 * them, in entries with `V` clear: walking the regions page by page found
 * them too, at 26 ms an exit for a Go program (plan K4). */
static int release_this_slot(void *ctx, virt_t va, uint32_t slot) {
    (void)ctx;
    (void)va;
    swap_release(slot);
    return KERR_OK;
}

static void release_every_slot(struct uproc *p) {
    (void)pgtable_for_each_swapped(&p->pt, USER_TOP, release_this_slot, NULL);
}

/* One user leaf given back: its whole span from the leaf's base, as
 * `drop_pages_counted` frees it. A frame with other holders (a `fork` share,
 * a device page's share) only loses this one. */
/* Once a hold has lasted half a millisecond, the lock goes to whoever waits
 * (`klock_let_others_in_when_long`): a big program's frames took 14-16 ms in
 * one hold (plan K4), and its tables 29 ms after them (K4.2). The table is
 * off every hart by then and its process can neither fault nor fork; `/proc`
 * may walk it meanwhile, which reads the entries' sizes and never the frames.
 * The tables go after the frames, the root taken away first: a walk that
 * comes then finds an empty address space (`pgtable_destroy_stepwise`). */

/* A teardown's count, and whether it may let others in: a process destroying
 * itself at its exit (not yet reapable, as its thread is still on a hart), or
 * an exec's old space in the process's own scratch (nobody else can name it).
 * `wait4`'s reaping relies on nothing else running before it is done. */
struct freeing {
    uint64_t freed;
    bool may_let_in;
};

static bool may_let_others_in(const struct uproc *p) {
    return p == uspace_current() || is_exec_scratch(p);
}

static int free_this_leaf(void *ctx, virt_t va, phys_t pa, uint64_t prot, uint64_t size) {
    struct freeing *f = ctx;
    uint64_t *freed = &f->freed;
    uint64_t span = size < PAGE_SIZE ? PAGE_SIZE : size;
    (void)va;
    (void)prot;
    (void)mem_free_pages(pa & ~(phys_t)(span - 1u), (uint32_t)(span / PAGE_SIZE));
    if (((*freed + span / PAGE_SIZE) >> 16) != (*freed >> 16)) {
        klock_tag(KLOCK_TAG_STEP + 0x100000u + ((*freed + span / PAGE_SIZE) >> 16)); /* progress */
    }
    if (f->may_let_in) {
        klock_let_others_in_when_long();
    }
    *freed += span / PAGE_SIZE;
    return KERR_OK;
}

/* **Every frame the address space maps, given back** — the tables say what
 * a process has; its regions do not list the ELF loader's text and data.
 * `pgtable_destroy` frees only the tables, so without this every exiting
 * process kept all its memory: ~20 MB a short Go command, 8 GiB gone in five
 * minutes of SSH sessions, after which the board froze (2026-12-15).
 *
 * **No remote fence.** Every hart that ran this table has switched `satp`
 * since (`uspace_release_address_space`, a load of another table), and every
 * switch is `csrw satp` + `sfence.vma zero, zero` — the guarantee freeing the
 * tables themselves already rests on. A remote fence here, from `wait4`
 * reaping a child while memory was exhausted, never completed (the holder sat
 * at this step's breadcrumb, 3 of 3 runs) and froze the board. */
static void free_every_frame(struct uproc *p) {
    struct freeing f = {0, may_let_others_in(p)};
    uint64_t began = timer_ns(), took;
    klock_tag(KLOCK_TAG_STEP + 8u); /* into the walk */
    (void)pgtable_for_each_leaf(&p->pt, USER_TOP, free_this_leaf, &f);
    uint64_t freed = f.freed;
    freed_frames += freed;
    took = (timer_ns() - began) / 1000000u;
    if (took > 100u) {
        kprintf("uspace: freeing pid %u's %llu frames took %llu ms\n", p->pid,
                (unsigned long long)freed, (unsigned long long)took);
    }
}

/* Destroys refused because the table was shared (`vfork`): each one, before
 * the fix, freed a live parent's address space. Read by the suite. */
static uint32_t shared_destroys_refused;

uint32_t uspace_shared_destroys_refused(void) {
    return shared_destroys_refused;
}

/* Steps 2-4 of a destroy: swap slots, files, and the table off every hart (and
 * the kernel's half out of it). A step over 5 ms in all is said, with each
 * one's share: that is how release_every_slot's 26 ms were found (plan K4). */
static void let_go_of_what_it_holds(struct uproc *p) {
    uint64_t t0 = timer_ns(), t1, t2, t3, t4; /* a step over 5 ms in all is said, with each one's share */
    klock_tag(KLOCK_TAG_STEP + 2u);
    release_every_slot(p);
    t1 = timer_ns();
    klock_tag(KLOCK_TAG_STEP + 3u);
    drop_every_file(p);
    t2 = timer_ns();
    /* Off every hart first: `unshare_kernel_mappings` edits this table, and
     * the exiting thread itself is still running on it. */
    klock_tag(KLOCK_TAG_STEP + 4u);
    sched_forget_address_space(p);
    t3 = timer_ns();
    unshare_kernel_mappings(&p->pt);
    t4 = timer_ns();
    if (t4 - t0 > 5000000u) {
        kprintf("uspace: destroying pid %u held the lock long: slots %llu us, files %llu, forget %llu, unshare %llu\n", p->pid,
                (unsigned long long)((t1 - t0) / 1000u), (unsigned long long)((t2 - t1) / 1000u),
                (unsigned long long)((t3 - t2) / 1000u), (unsigned long long)((t4 - t3) / 1000u));
    }
}

void uspace_destroy(struct uproc *p) {
    /* **Before the `built` test**, because a process can hold filters
     * without having an address space: `uspace_fork` allocates them first,
     * and a failure after that point would leak every one of them. */
    klock_tag(KLOCK_TAG_STEP + 1u); /* breadcrumbs for `KLOCK STUCK`: which step holds the lock */
    seccomp_release(p);
    if (!p->built) {
        return;
    }
    if (p->shares_pt) {
        /* The table is another process's (`vfork`): nothing of it is ours. */
        shared_destroys_refused++;
        p->built = false;
        return;
    }
    let_go_of_what_it_holds(p);
    klock_tag(KLOCK_TAG_STEP + 5u);
    free_every_frame(p);
    klock_tag(KLOCK_TAG_STEP + 6u);
    pgtable_destroy_stepwise(&p->pt, may_let_others_in(p) ? klock_let_others_in_when_long : NULL);
    klock_tag(KLOCK_TAG_STEP + 7u);
    vma_clear(&p->vmas);
    p->built = false;
}

/* On the way back to user mode: take the preemption the tick asked for.
 *
 * `sched_yield_now` may not come back for a while — another thread runs on
 * its own kernel stack — but when it does, this frame is intact and the
 * trap return carries on, which is the whole point of a kernel stack per
 * thread. */
/* Frames that could not possibly belong to user mode, and how many. */
static uint32_t impossible_frames;

uint32_t uspace_impossible_frames(void) {
    return impossible_frames;
}

/* **A frame that cannot be a user frame**, caught on the way out instead of
 * as a fault afterwards.
 *
 * A user thread's `sepc` and stack pointer are both below `USER_TOP`, always
 * — there is nothing a program can do to make either one a kernel address.
 * So a frame about to be returned through that holds one is not a program's
 * mistake, it is this kernel having restored the wrong registers, and the
 * fault it causes happens later and somewhere else.
 *
 * Measured, once in roughly twenty runs on the board: `store access fault
 * at sepc 0x4020f3fe, stval 0x40000000` with `sp 0x407b7e30` — a PC inside
 * the kernel's own text and a stack pointer in the kernel's identity map,
 * reported as a fault "in user code". By then everything that could say
 * where those values came from is gone. This says it at the moment of
 * restoration, with the thread and the hart that did it, which is the whole
 * difference between a signature and a cause.
 *
 * Reported once and then counted: the frame is left alone, because refusing
 * to return would strand the thread and the program's own fault handling is
 * still the most informative thing that can happen next. */
static void check_the_frame_is_user(const struct trapframe *tf) {
    bool bad_pc = tf->sepc == 0 || tf->sepc >= USER_TOP;
    bool bad_sp = tf->x[2] == 0 || tf->x[2] >= USER_TOP;
    if (!bad_pc && !bad_sp) {
        return;
    }
    if (impossible_frames++ == 0) {
        kprintf("\nuspace: **this frame cannot be a user frame** (pid %u tid %llu):"
                " sepc %016llx sp %016llx sstatus %016llx\n",
                uspace_current() != NULL ? uspace_current()->pid : 0u,
                (unsigned long long)sched_current_tid(), (unsigned long long)tf->sepc,
                (unsigned long long)tf->x[2], (unsigned long long)tf->sstatus);
    }
}

static void report_fatal_fault(void);

/* Ends the running process if a signal nothing handles is pending —
 * through the ordinary exit path, since it may be a child. */
static bool ended_by_a_signal(void) {
    uint32_t fatal = 0;
    if (!signal_is_fatal(&fatal)) {
        return false;
    }
    kprintf("\nuspace: pid %u killed by signal %u\n",
            uspace_current() != NULL ? uspace_current()->pid : 0u, fatal);
    report_fatal_fault();
    uspace_exit(-(int64_t)fatal);
    return true;
}

static void on_user_return(struct trapframe *tf) {
    trap_cost_point(16);
    check_the_frame_is_user(tf);
    trap_cost_point(17);
    /* **The usual return has nothing to do** (plan K4.2 stage 1): nobody wants this thread ended,
     * frozen or off its hart, no signal waits for it, and the hart's timer is armed for what still
     * holds. Looked at once, here; everything below is for the returns that have something. */
    if (sched_return_is_plain() && signal_return_is_plain()) {
        trap_cost_point(18);
        return;
    }
    /* A thread its process's exit ended while it held a lock finished its
     * kernel work and leaves here, before user mode (`sched_hold`). */
    sched_leave_if_ended();
    klock_tag(KLOCK_TAG_STEP + 0x21u); /* the way back, step by step, for /proc/klockphases: after the ended-thread check */
    if (sched_take_preempt_request()) {
        sched_yield_now();
    }
    klock_tag(KLOCK_TAG_STEP + 0x22u); /* after the preemption */
    /* A signal raised by something other than a fault — `tgkill`, which is
     * how a runtime preempts a goroutine — is delivered **here**, on the way
     * out, rather than where it was raised. A signal raised inside a syscall
     * must not rewrite the frame that syscall is still using, and the frame
     * is only finished with at this point.
     *
     * A fault's signal is the exception and is delivered where it happens,
     * because the handler must start *instead of* the faulting instruction
     * rather than after it. */
    if (ended_by_a_signal()) {
        return;
    }
    /* Paused here by the freezer, holding nothing: after a fatal signal was
     * looked for, so SIGKILL ends a frozen program (`sched_freeze_all`). */
    klock_tag(KLOCK_TAG_STEP + 0x23u); /* after the fatal-signal look */
    sched_freeze_if_asked();
    /* A frame delivery could not write ends the process now, not at the
     * next trap: the thread's stack is unusable, and with dynamic ticks the
     * next trap may be seconds away. */
    if (!signal_deliver(tf) && ended_by_a_signal()) {
        return;
    }
    klock_tag(KLOCK_TAG_STEP + 0x37u); /* after the signal delivery */
    signal_finish_return(tf);
    klock_tag(KLOCK_TAG_STEP + 0x38u); /* after the signal's return was finished: the timer's arming is next */
    /* **On the way back to user mode, say when to be interrupted next.**
     * Every trap can change the answer — a syscall that blocked, a signal
     * that woke something, a thread that ended — and this is the one place
     * every one of them passes through. `timer_arm_at` skips the firmware
     * call when the answer has not changed, which it usually has not. */
    sched_arm_timer();
    klock_tag(KLOCK_TAG_STEP + 0x39u); /* armed: what is left is the trap's own way out */
}

/* A fault on an address that **is** mapped, which means this hart's TLB had
 * not caught up.
 *
 * It is the other half of only flushing locally when a mapping is added: a
 * hart that was not told fences itself here and retries the instruction, and
 * the cost is one spurious fault instead of a machine-wide fence on every
 * `mmap`. The fault is genuinely spurious — the tables say the access is
 * allowed — so retrying is not a guess.
 *
 * `sepc` is deliberately left alone: the faulting instruction runs again.
 */
/* Resolves a store to a page two address spaces share.
 *
 * The page is read-only with `PTE_COW` set, so the store faulted. What
 * happens next depends on how many holders the frame still has:
 *
 *   - **One.** Everyone else has gone, so there is nothing to copy: give the
 *     write bit back and let the store proceed. A process that forks in a
 *     loop would otherwise copy the same page every time.
 *   - **More than one.** A private copy is made, the old frame loses this
 *     holder, and the new one is mapped writable.
 *
 * The mapping is only ever made *more* permissive for this hart, so a local
 * fence is enough: another hart that still has the read-only entry is
 * correct to have it — the page really is read-only for the other process.
 */
static uint32_t cow_copies;
static uint32_t cow_takeovers;

static bool resolve_copy_on_write(struct trapframe *tf) {
    virt_t va = tf->stval & ~(virt_t)(PAGE_SIZE - 1u);
    /* **The faulting thread's process, not "the" process.**
     *
     * This used the single global that `uspace_run` sets to the first
     * process and never changes, which was right while there was only ever
     * one. With a real `fork` there are two, and the child's first store to
     * a copy-on-write page was resolved against the *parent's* page tables:
     * the parent's entry was made writable, the child's was not, and the
     * child faulted on the same instruction for ever — silently, because a
     * handled fault prints nothing. Isolation starts with knowing whose
     * address space the fault is in. */
    struct uproc *me = uspace_current();
    if ((tf->scause & ~SCAUSE_INTERRUPT) != EXC_STORE_PAGE_FAULT || me == NULL) {
        return false;
    }
    return uspace_break_cow(me, va);
}

/* Copies a shared page into a frame of the writer's own and maps that.
 *
 * **Every hart that runs this process forgets the old frame, before it is
 * given back.** The flush was local, so the process's other threads went on
 * reading the frame it had just left: the other process's from then on, and
 * anybody's once that one let go of it (found 2026-12-19, by a thread whose
 * counter lost increments: it read the old count and stored into the new
 * frame). Only harts with this table loaded can remember it, so a process
 * on one hart pays nothing more. */
static bool copy_for_the_writer(struct uproc *me, virt_t va, phys_t phys, uint64_t prot) {
    phys_t fresh = 0;
    if (mem_alloc_user_pages(1, 1, &fresh) != KERR_OK) {
        return false;
    }
    copy_to_frames(fresh, frame_at(phys), PAGE_SIZE);
    (void)pgtable_unmap(&me->pt, va);
    if (pgtable_map(&me->pt, va, fresh, PAGE_SIZE, prot) != KERR_OK) {
        (void)mem_free_pages(fresh, 1);
        return false;
    }
    if (sched_space_is_elsewhere(me)) {
        mmu_flush_tlb_everywhere();
    } else {
        mmu_flush_tlb_local_page(va);
    }
    (void)mem_free_pages(phys, 1); /* one holder fewer, not necessarily freed */
    cow_copies++;
    return true;
}

/* Gives a process its own copy of a shared page, or takes the last one over.
 *
 * **Reachable from a syscall as well as from a fault**, which is the whole
 * reason it is now a function of its own. `fork` write-protects the pages
 * the two processes share, so a page that is present, user and read-only is
 * not necessarily one the process may not write — it is usually one it has
 * not written *yet*. A fault resolves that; a syscall validating a pointer
 * into the same page did not, and refused with EFAULT instead.
 *
 * That is not a rare corner. `wait4` is the first thing a parent does after
 * forking, and it writes the status through a pointer that is almost always
 * on the stack page the fork has just write-protected. So every
 * `wait4(pid, &status, ...)` after a fork failed, and a Go init built on it
 * looked as though its waits never returned — its reaper read the EFAULT as
 * "no children yet" and went back to sleep.
 *
 * Returns false when the page is not copy-on-write at all, which is the
 * caller's signal that the refusal is real.
 */
static bool uspace_break_cow(struct uproc *me, virt_t va) {
    phys_t phys = 0;
    uint64_t prot = 0, size = 0;
    if (me == NULL) {
        return false;
    }
    if (!pgtable_lookup(&me->pt, va, &phys, &prot, &size) || (prot & PTE_COW) == 0) {
        if (cow_copies + cow_takeovers < 6u && syscall_tracing_errors()) {
            kprintf("cow: pid %u asked about %016llx: mapped %u prot %llx\n", me->pid,
                    (unsigned long long)va,
                    pgtable_lookup(&me->pt, va, &phys, &prot, &size) ? 1u : 0u,
                    (unsigned long long)prot);
        }
        return false;
    }
    if (cow_copies + cow_takeovers < 6u && syscall_tracing_errors()) {
        kprintf("cow: pid %u copying %016llx (%u holders)\n", me->pid, (unsigned long long)va,
                mem_page_shares(phys & ~(phys_t)(PAGE_SIZE - 1u)));
    }
    phys &= ~(phys_t)(PAGE_SIZE - 1u);
    if (mem_page_shares(phys) <= 1u) {
        (void)pgtable_unmap(&me->pt, va);
        if (pgtable_map(&me->pt, va, phys, PAGE_SIZE, (prot & ~PTE_COW) | PTE_W) !=
            KERR_OK) {
            return false;
        }
        cow_takeovers++;
        mmu_flush_tlb_local_page(va);
        return true;
    }
    return copy_for_the_writer(me, va, phys, (prot & ~PTE_COW) | PTE_W);
}

/* **Demand paging**: a fault inside a region the process was given, on a
 * page that has no frame yet, is backed here rather than at `mmap`.
 *
 * Why it needs the region record and not the page tables: an unbacked page
 * and an address nobody ever asked for are indistinguishable to the page
 * tables, and backing the second would turn a wild pointer into a silently
 * working one — the opposite of what a fault is for. `vma_find` answers
 * the question the tables cannot.
 *
 * A `PROT_NONE` region stays unbacked on purpose: it is a reservation, and
 * touching it is a fault the program has earned. So is a write to a region
 * that is only readable — the rights come from the region, which is the
 * whole reason they are recorded with it.
 *
 * What this buys is the thing the roadmap asked for: a mapping now costs
 * its pages when they are *touched*, so a runtime that maps a large arena
 * and uses a corner of it pays for the corner. What it costs is a fault per
 * first touch, which is why `MAP_POPULATE` exists for callers that would
 * rather pay up front.
 */
/* Pages brought back from swap, and pages sent out to it. */
static uint64_t pages_in_from_swap;
static uint64_t pages_out_to_swap;

void uspace_swap_report(uint64_t *in, uint64_t *out) {
    *in = pages_in_from_swap;
    *out = pages_out_to_swap;
}

/* **A page that is out in swap**, brought back where it was.
 *
 * This runs before `back_on_demand` and the order is the whole point: both
 * are faults on an address the page tables call absent, and the difference
 * between them is an entry that remembers a slot. Backing a swapped page
 * with a fresh zero page instead would lose its contents and report
 * nothing, which is the worst way to lose memory.
 *
 * The page comes back with the region's rights rather than the ones it had,
 * for the same reason demand paging uses them: the region is the authority
 * on what a process may do with an address, and a page that went out
 * read-only and came back writable would be a permission appearing out of
 * nowhere. */
static bool page_in_from_swap(struct trapframe *tf) {
    uint64_t code = tf->scause & ~SCAUSE_INTERRUPT;
    struct uproc *me = uspace_current();
    const struct vma *region;
    virt_t page;
    uint32_t slot = 0;
    phys_t frame = 0;
    if (code != EXC_INSN_PAGE_FAULT && code != EXC_LOAD_PAGE_FAULT &&
        code != EXC_STORE_PAGE_FAULT) {
        return false;
    }
    if (me == NULL) {
        return false;
    }
    page = tf->stval & ~(virt_t)(PAGE_SIZE - 1u);
    if (!pgtable_swapped_slot(&me->pt, page, &slot)) {
        return false;
    }
    region = vma_find(regions_of(me), page);
    if (region == NULL || region->prot == 0) {
        return false; /* the record and the entry disagree: not ours to fix */
    }
    if (mem_alloc_user_pages(1, 1, &frame) != KERR_OK) {
        return false;
    }
    if (swap_in(slot, frame) != KERR_OK) {
        mem_free_pages(frame, 1);
        return false;
    }
    if ((region->prot & PROT_EXEC) != 0) {
        mmu_sync_code_everywhere(); /* before the page can be reached: the harts may remember the frame's last tenant */
    }
    if (pgtable_map(&me->pt, page, frame, PAGE_SIZE, prot_bits(region->prot)) != KERR_OK) {
        mem_free_pages(frame, 1);
        return false;
    }
    pages_in_from_swap++;
    published_addition();
    return true;
}

/* The regions a process's faults are judged by: its own, or, for a `vfork`
 * child, those of the process whose tables it runs on (it has none of its
 * own, and the pages it touches first are its parent's: a `.bss` page left
 * to its first touch, a stack page). The owner is there while it is
 * borrowed from: ending and `execve` wait for the borrowers. */
static const struct vma_set *regions_of(const struct uproc *p) {
    for (uint32_t i = 0; p->shares_pt && i < PROC_MAX; i++) {
        const struct uproc *o = &procs[i];
        if (o->used && o->built && !o->shares_pt && o->pt.root == p->pt.root) {
            return &o->vmas;
        }
    }
    return &p->vmas;
}

static bool back_on_demand(struct trapframe *tf) {
    uint64_t code = tf->scause & ~SCAUSE_INTERRUPT;
    struct uproc *me = uspace_current();
    const struct vma *region;
    virt_t page;
    phys_t phys = 0;
    uint64_t flags = 0, size = 0;
    uint32_t want;
    if (code != EXC_INSN_PAGE_FAULT && code != EXC_LOAD_PAGE_FAULT &&
        code != EXC_STORE_PAGE_FAULT) {
        return false;
    }
    if (me == NULL) {
        return false;
    }
    page = tf->stval & ~(virt_t)(PAGE_SIZE - 1u);
    /* Already mapped: this is somebody else's fault to handle — a
     * copy-on-write store, or a stale translation. */
    if (pgtable_lookup(&me->pt, page, &phys, &flags, &size)) {
        return false;
    }
    region = vma_find(regions_of(me), tf->stval);
    if (region == NULL || region->prot == 0) {
        /* **Which address, and whether there was a region at all.**
         *
         * A forked child dying on an instruction fetch at its own entry is
         * either a page that was never given to it or an address it has no
         * claim on, and the region record is what separates those. If this
         * says "no region" for the program's entry point, the parent's text
         * is mapped but unrecorded — so `give_address_space`, which walks
         * the regions, never copied it. Capped, because a reservation is
         * *supposed* to keep faulting and would otherwise flood this. */
        static uint32_t said;
        /* Under `minikern.errors` since 2026-11-01: a runtime that recovers
         * from nil dereferences (Go) takes this on purpose, and the line
         * cost ~8 ms of console time with the kernel lock held. */
        if (said < 5u && syscall_tracing_errors()) {
            said++;
            kprintf("demand: pid %u fault at %016llx: %s\n", me->pid,
                    (unsigned long long)tf->stval,
                    region == NULL ? "no region claims it" : "a reservation with no rights");
        }
        return false; /* not ours, or a reservation that must keep faulting */
    }
    want = code == EXC_INSN_PAGE_FAULT ? PROT_EXEC
                                       : (code == EXC_STORE_PAGE_FAULT ? PROT_WRITE : PROT_READ);
    if ((region->prot & want) == 0) {
        return false; /* the region does not allow what was attempted */
    }
    /* **Only here, on a fault from a running program.**
     *
     * The first version reclaimed inside `back_one_page`, which every path
     * that maps a page goes through — including the ELF loader building a
     * process. That is a path where the *kernel* writes into the new
     * process's pages directly, not through a fault: the loader copies
     * segments and builds the start stack by storing to those addresses. So
     * the clock could page out a stack page the loader was in the middle of
     * filling, free the frame back to the allocator, and the loader would
     * carry on writing into memory that now belonged to something else.
     *
     * The board showed it as a boot that stopped with no output at all,
     * which is what memory corruption during process construction looks
     * like from outside.
     *
     * A fault is the right place on its own merits: it is the moment a
     * *running* program needs a page, every page it owns is one it faulted
     * for, and nothing else is holding a direct reference to them. */
    if (fault_trace > 0) {
        fault_trace--;
        kprintf("uspace: fault at %llx (free %u)\n", (unsigned long long)page,
                mem_free_pages_count());
    }
    klock_tag(KLOCK_TAG_STEP + 0x16u);
    reclaim_if_short(me);
    klock_tag(KLOCK_TAG_STEP + 0x17u);
    demand_was_a_file = region->file != NULL;
    if (back_for_region(me, region, page) != KERR_OK) {
        return false; /* out of memory: a fault the process must be told about */
    }
    demand_pages++;
    published_addition();
    return true;
}

static bool retry_after_stale_translation(struct trapframe *tf) {
    uint64_t code = tf->scause & ~SCAUSE_INTERRUPT;
    uint64_t want;
    phys_t phys = 0;
    uint64_t flags = 0, size = 0;
    if (code == EXC_INSN_PAGE_FAULT) {
        want = PTE_X;
    } else if (code == EXC_LOAD_PAGE_FAULT) {
        want = PTE_R;
    } else if (code == EXC_STORE_PAGE_FAULT) {
        want = PTE_W;
    } else {
        return false;
    }
    /* The faulting thread's process, for the same reason the copy-on-write
     * handler needs it: a stale translation belongs to one address space. */
    {
        struct uproc *me = uspace_current();
        if (me == NULL || !pgtable_lookup(&me->pt, tf->stval, &phys, &flags, &size)) {
            return false;
        }
    }
    /* Mapped, for user mode, with the right to do what was attempted — so
     * the tables and the hardware disagree, and the hardware is the one
     * holding something out of date. */
    if ((flags & want) == 0 || (flags & PTE_U) == 0) {
        return false;
    }
    /* **`A` clear is not a stale translation: it is this core asking
     * software to set it.**
     *
     * RISC-V lets an implementation either update `A`/`D` itself or fault
     * so that software can, and the JH7110's U74 faults. Nothing here had
     * ever met that, because `pgtable_map` pre-sets both bits — so the
     * first page whose `A` was cleared (by the reclaim clock) faulted, was
     * found mapped and permitted, was "retried", and faulted again for
     * ever. One cleared bit hung the machine, with no output, on the first
     * instruction the program fetched afterwards.
     *
     * Setting it here is what a kernel that uses `A` has to do, and it is
     * why the clock can exist at all. `D` goes with it on a store, because
     * a core that faults for one faults for the other. */
    if ((flags & PTE_A) == 0) {
        struct uproc *me = uspace_current();
        if (me != NULL && pgtable_set_accessed(&me->pt, tf->stval, code == EXC_STORE_PAGE_FAULT)) {
            accessed_faults++;
            mmu_flush_tlb_local_page(tf->stval);
            return true;
        }
    }
    stale_faults++;
    mmu_flush_tlb_local_page(tf->stval);
    return true;
}

/* A fault the program has asked to be told about.
 *
 * This is what makes a nil pointer dereference a **recoverable panic** in Go
 * rather than a dead process: the runtime installs a SIGSEGV handler, reads
 * the faulting address out of the frame this builds, and raises a Go panic.
 * Without it the same program dies, and the difference shows up in ordinary
 * code — any `recover` around a nil dereference.
 *
 * `SEGV_MAPERR` means "nothing is mapped there", which is exactly what a
 * nil dereference is, and a runtime treats that code differently from an
 * access violation. */
/* page_fault_signal says what a page fault nothing resolved means: no
 * memory there (MAPERR), a file mapping past its file's end (`SIGBUS`), or
 * memory the program may not use that way (ACCERR). */
static struct fault_signal page_fault_signal(virt_t at) {
    const struct vma *r = vma_find(&uspace_current()->vmas, at);
    if (r == NULL) {
        return (struct fault_signal){SIGSEGV, SEGV_MAPERR};
    }
    if (r->prot != 0 && past_the_file(r, at & ~(virt_t)(PAGE_SIZE - 1u))) {
        return (struct fault_signal){SIGBUS, BUS_ADRERR};
    }
    return (struct fault_signal){SIGSEGV, SEGV_ACCERR};
}

/* signal_of_fault is the signal a user fault raises; signo 0 for a trap that
 * raises none. */
static struct fault_signal signal_of_fault(const struct trapframe *tf) {
    switch (tf->scause & ~SCAUSE_INTERRUPT) {
    case EXC_INSN_PAGE_FAULT:
    case EXC_LOAD_PAGE_FAULT:
    case EXC_STORE_PAGE_FAULT:
        return page_fault_signal(tf->stval);
    case EXC_LOAD_MISALIGNED:
    case EXC_STORE_MISALIGNED:
        return (struct fault_signal){SIGBUS, BUS_ADRALN};
    case EXC_ILLEGAL_INSN:
        return (struct fault_signal){SIGILL, ILL_ILLOPC};
    default:
        return (struct fault_signal){0, 0};
    }
}

/* The last fault that became a signal, kept so that a process the signal
 * ends can be said to have died *there*: "killed by signal 11" alone names
 * no place, and a ported program (Firefox, 2026-12-24) dies with nothing
 * else to go by. A fault a handler takes (Go's nil dereferences, thousands
 * of them) is never printed: only the one that kills. */
static struct {
    uint32_t pid;
    uint64_t cause, sepc, stval, ra, a0, a1, a2, sp, tid;
    char thread[16]; /* the faulting thread's name: which of a program's many it was */
} last_fault;

static void note_fault(const struct trapframe *tf) {
    last_fault.pid = uspace_current()->pid;
    last_fault.cause = tf->scause, last_fault.sepc = tf->sepc, last_fault.stval = tf->stval;
    last_fault.ra = tf->x[1], last_fault.a0 = tf->x[10], last_fault.a1 = tf->x[11], last_fault.a2 = tf->x[12];
    last_fault.sp = tf->x[2], last_fault.tid = sched_current_tid();
    {
        const char *name = sched_thread_name();
        uint32_t n = 0;
        while (name != NULL && name[n] != '\0' && n + 1u < sizeof last_fault.thread) {
            last_fault.thread[n] = name[n];
            n++;
        }
        last_fault.thread[n] = '\0';
    }
}

/* Where an address lies in the process: its region's start and the file
 * offset the region begins at, from which a library and a place in it can
 * be worked out (`readelf -l`: the segment with that offset). */
static void report_place(const char *what, struct uproc *p, uint64_t addr) {
    const struct vma *r = vma_find(&p->vmas, addr);
    if (r == NULL) {
        kprintf("uspace:   %s %016llx is in no mapping\n", what, (unsigned long long)addr);
        return;
    }
    kprintf("uspace:   %s %016llx is %llx into the mapping at %016llx (file offset %llx, %s)\n", what,
            (unsigned long long)addr, (unsigned long long)(addr - r->start), (unsigned long long)r->start,
            (unsigned long long)r->offset, r->file != NULL ? "a file's" : "anonymous");
}

/* The address a fault was at: the region it is in, with its rights and
 * kind, or the one that ends below it and how far below: a store that ran
 * off the end of a mapping names the mapping it ran off (2026-12-26). */
static void report_fault_address(struct uproc *p, uint64_t addr) {
    const struct vma *r = vma_find(&p->vmas, addr), *below = NULL;
    for (uint32_t i = 0; r == NULL && i < p->vmas.n; i++) {
        const struct vma *v = &p->vmas.v[i];
        if (v->end <= addr && (below == NULL || v->end > below->end)) {
            below = v;
        }
    }
    r = r != NULL ? r : below;
    if (r == NULL) {
        return;
    }
    kprintf("uspace:   the address is %s the mapping %016llx..%016llx (prot %x, flags %x, file offset %llx, %s)%s\n",
            below == NULL ? "in" : "past", (unsigned long long)r->start, (unsigned long long)r->end, r->prot, r->flags,
            (unsigned long long)r->offset, r->file != NULL ? "a file's" : "anonymous",
            below != NULL && below->end == addr ? ": right at its end" : "");
}

#define SPACE_CALLS_SHOWN 40u
#define SPACE_CALLS_NEAR (2ull << 20) /* a neighbour's call that took more than it named is this close */

/* The address-space calls of the process that came within 2 MiB of the
 * fault's address, the latest forty: who mapped it, moved it, changed its
 * rights or took it away (core/spacelog.h). Nothing when no kept call did. */
static void report_space_calls(uint32_t pid, uint64_t addr) {
    static struct spacelog_entry about[SPACE_CALLS_SHOWN];
    uint32_t n = spacelog_near(pid, addr, SPACE_CALLS_NEAR, about, SPACE_CALLS_SHOWN);
    for (uint32_t i = 0; i < n; i++) {
        kprintf("uspace:   before it: thread %llu %s(%llx, %llx, %llx) = %llx\n", (unsigned long long)about[i].tid,
                spacelog_name(about[i].nr), (unsigned long long)about[i].at, (unsigned long long)about[i].bytes,
                (unsigned long long)about[i].more, (unsigned long long)about[i].result);
    }
}

#define LATEST_CALLS_SHOWN 6u

/* The process's latest address-space calls whatever they named, and its
 * regions next to the address with whether the set is in order: a mapping
 * that vanished with no call naming it shows as a gap between these two. */
static void report_space_lately(struct uproc *p, uint64_t addr) {
    static struct spacelog_entry latest[LATEST_CALLS_SHOWN];
    uint32_t n = spacelog_latest(p->pid, latest, LATEST_CALLS_SHOWN), out_of_order = 0;
    for (uint32_t i = 0; i < n; i++) {
        kprintf("uspace:   lately: thread %llu %s(%llx, %llx, %llx) = %llx\n", (unsigned long long)latest[i].tid,
                spacelog_name(latest[i].nr), (unsigned long long)latest[i].at, (unsigned long long)latest[i].bytes,
                (unsigned long long)latest[i].more, (unsigned long long)latest[i].result);
    }
    for (uint32_t i = 0; i < p->vmas.n; i++) {
        const struct vma *v = &p->vmas.v[i];
        out_of_order += i > 0 && v->start < p->vmas.v[i - 1u].end ? 1u : 0u;
        if (v->end + SPACE_CALLS_NEAR > addr && v->start < addr + SPACE_CALLS_NEAR) {
            kprintf("uspace:   region %u: %llx..%llx prot %x flags %x%s\n", i, (unsigned long long)v->start,
                    (unsigned long long)v->end, v->prot, v->flags, v->file != NULL ? " file" : "");
        }
    }
    kprintf("uspace:   %u regions, %u out of order, %u misplaced mappings, %u unrecorded\n", p->vmas.n, out_of_order,
            uspace_misplaced_mappings(), unrecorded_regions);
}

#define FAULT_TEXT 96u

/* Up to FAULT_TEXT printable characters at a user address into out (one
 * more for the end): how many, 0 when the address is not readable or what
 * is there is not text of at least four characters. */
static uint32_t text_at(uint64_t addr, char *out) {
    uint32_t n = 0;
    while (n < FAULT_TEXT && uspace_copy_in(&out[n], addr + n, 1u) == KERR_OK && out[n] >= ' ' && out[n] <= '~') {
        n++;
    }
    out[n] = '\0';
    return n >= 4u ? n : 0u;
}

/* What an argument register of the dying program points at, when that is
 * text, or a pointer to text: a program that ends itself on purpose (an
 * assertion's deliberate store to nothing) has usually just put its reason
 * in one of them, or in a variable one of them names. */
static void report_text_of(const char *reg, uint64_t value) {
    char text[FAULT_TEXT + 1u];
    uint64_t behind = 0;
    if (text_at(value, text) != 0) {
        kprintf("uspace:   %s points at \"%s\"\n", reg, text);
    } else if (uspace_copy_in(&behind, value, 8u) == KERR_OK && text_at(behind, text) != 0) {
        kprintf("uspace:   %s points at a pointer to \"%s\"\n", reg, text);
    }
}

/* What memory holds at a faulting pc, to set beside what the hart says it
 * ran (stval, for an illegal instruction): when memory holds a sound
 * instruction and the hart trapped on it all the same, the hart ran what its
 * instruction cache remembered of the page, not what the page holds now. */
static void report_code_at(uint64_t pc) {
    uint32_t word = 0;
    if (uspace_copy_in(&word, pc, sizeof word) == KERR_OK) {
        kprintf("uspace:   memory at the pc holds %08x\n", word);
    } else {
        kprintf("uspace:   memory at the pc cannot be read\n");
    }
}

/* What is known of the fault that ended the running process, if that is
 * what its fatal signal came from. */
static void report_fatal_fault(void) {
    struct uproc *p = uspace_current();
    if (p == NULL || last_fault.pid != p->pid) {
        return;
    }
    kprintf("uspace:   its last fault: %s, stval %016llx, a0 %016llx a1 %016llx a2 %016llx\n",
            trap_cause_name(last_fault.cause), (unsigned long long)last_fault.stval,
            (unsigned long long)last_fault.a0, (unsigned long long)last_fault.a1, (unsigned long long)last_fault.a2);
    kprintf("uspace:   in thread %llu \"%s\", sp %016llx\n", (unsigned long long)last_fault.tid, last_fault.thread,
            (unsigned long long)last_fault.sp);
    report_fault_address(p, last_fault.stval);
    report_space_calls(p->pid, last_fault.stval);
    report_fault_address(p, last_fault.sp);
    report_place("pc", p, last_fault.sepc);
    report_code_at(last_fault.sepc);
    report_place("ra", p, last_fault.ra);
    report_text_of("a0", last_fault.a0);
    report_text_of("a1", last_fault.a1);
    report_text_of("a2", last_fault.a2);
    last_fault.pid = 0;
}

static bool fault_becomes_a_signal(struct trapframe *tf) {
    struct fault_signal raised = uspace_current() != NULL ? signal_of_fault(tf)
                                                          : (struct fault_signal){0, 0};
    if (raised.signo == 0) {
        return false;
    }
    note_fault(tf);
    klock_tag(KLOCK_TAG_STEP + 0x30u);
    signal_raise_fault(raised.signo, tf->stval, raised.code);
    /* Delivered here rather than on the way out, because the frame this
     * rewrites is the faulting one: the handler must start instead of the
     * instruction that faulted, not after it. */
    klock_tag(KLOCK_TAG_STEP + 0x31u);
    return signal_deliver(tf);
}

/* Faults the kernel resolved and returned from.
 *
 * **A handled fault prints nothing**, which is right when there are a few of
 * them and hides a disaster when there are millions: a handler that resolves
 * a fault without actually changing anything leaves the instruction to fault
 * again, for ever, in complete silence. Counting them is how that looks like
 * something. */
static uint32_t handled_faults;

/* **What the faults are, and what each kind costs** (plan K4.3, 2026-12-29):
 * before a lock is made for each address space it has to be known which
 * faults its first step would take out of the kernel lock. Counted and timed
 * here, where each kind is told apart; all of it under the kernel lock, as
 * the handler is. Read as /proc/faults. */
static struct uspace_fault_time fault_times[USPACE_FAULT_KINDS];

static void time_a_fault(enum uspace_fault_kind kind, uint64_t began) {
    uint64_t took = timer_ns() - began;
    fault_times[kind].count++;
    fault_times[kind].ns += took;
    fault_times[kind].worst_ns = took > fault_times[kind].worst_ns ? took : fault_times[kind].worst_ns;
}

struct uspace_fault_time uspace_fault_time(enum uspace_fault_kind kind) {
    return (unsigned)kind < USPACE_FAULT_KINDS ? fault_times[kind] : (struct uspace_fault_time){0};
}

static void trace_handled_fault(const struct trapframe *tf, const char *how) {
    /* The first few only: a loop announces itself in ten lines, and ten
     * thousand would be the same disaster with the evidence scrolled off. */
    if (handled_faults > 12u || !syscall_tracing_errors()) {
        return;
    }
    kprintf("fault: %s at sepc %016llx, stval %016llx (%s)\n", trap_cause_name(tf->scause),
            (unsigned long long)tf->sepc, (unsigned long long)tf->stval, how);
}

/* Whether an address is one no user program could have been executing.
 *
 * **Not a comparison against a constant.** This kernel is identity-mapped in
 * the bottom half, so its own text is *below* `USER_TOP` and passes every
 * naive range test — the roadmap's top-half item exists partly because of
 * that, and two security holes came from the same place. The question that
 * can be answered correctly today is the one the hardware asks: is this
 * address mapped as user-executable? A pc that is not cannot have been
 * fetched in user mode, whatever its numeric value.
 *
 * Unmapped counts as the kernel's too, which is deliberate: the case this
 * was written for is an instruction fetch from kernel text whose mapping has
 * gone, and treating "no mapping" as a user fault is how that was misread as
 * a program producing no output.
 */
/* sstatus.SPP: the mode the trap came from, 1 for supervisor. A kernel that
 * calls through a null pointer traps with a low pc, in user space's range,
 * and only this bit tells it from a program's fault (E2.9 met one: the
 * fences' ports unset without the GPU). */
#define SSTATUS_SPP_BIT (1ull << 8)

static bool pc_outside_user_space(virt_t pc) {
    const struct pgtable *kernel = mmu_kernel_table();
    phys_t phys = 0;
    uint64_t flags = 0, size = 0;
    if (kernel == NULL) {
        return false;
    }
    /* **Asked of the kernel's table, not the faulting process's.**
     *
     * The first version asked the process and called anything unmapped the
     * kernel's — which is every instruction page fault there is, since an
     * instruction page fault *means* the page is not mapped. It turned a
     * correct user fault into "the kernel itself faulted" and would have
     * sent the next reader exactly as far wrong as the heading it replaced.
     *
     * The kernel's own table answers without depending on the mapping that
     * just failed: kernel text is in it without `PTE_U`, and a user
     * program's text is not in it at all — this board loads programs at
     * 0x10000, below the DRAM the bottom-half identity map covers. */
    if (!pgtable_lookup(kernel, pc, &phys, &flags, &size)) {
        return false;
    }
    return (flags & PTE_U) == 0;
}

/* Whether this was an `execve` that failed: one that succeeded moved `sepc`
 * to the new program's entry, one that was refused left it on its `ecall`.
 *
 * **Without this a refused exec was retried for ever.** The program's `a0`
 * now held the error, so the retry read the error as the path, failed with
 * EFAULT, and retried that — a vfork child spinning on one hart with its
 * parent waiting, which is how a 20 MB blog binary over the 16 MB limit
 * looked: no message, no exit, just a process that never started. */
static bool exec_refused(bool exec, const struct trapframe *tf, uint64_t at) {
    return exec && tf->sepc == at;
}

static bool on_user_trap(struct trapframe *tf) {
    uint64_t began;
    if ((tf->scause & SCAUSE_INTERRUPT) != 0) {
        return false; /* an interrupt: the trap layer deals with those */
    }
    if ((tf->scause & ~SCAUSE_INTERRUPT) == EXC_ECALL_FROM_U) {
        bool step = syscall_steps_over_ecall(tf);
        uint64_t nr = tf->x[17], a0 = tf->x[10];
        bool exec = nr == SYS_EXECVE, timed = tf->x[13] != 0; /* futex's timeout is argument 3 */
        uint64_t at = tf->sepc;
        (void)syscall_dispatch(tf);
        if (step && (int64_t)tf->x[10] == KERR_INTR && sig_call_restarts(nr, timed)) {
            signal_note_interrupted(a0, at);
        }
        /* Past the `ecall`, or the process makes the same call for ever.
         * `ecall` is always 4 bytes, unlike most of this ISA.
         *
         * Asked **before** the call, because `rt_sigreturn` replaces the
         * whole register set — including the syscall number this would be
         * read from afterwards. A refused `execve` left `sepc` on its
         * `ecall`, and is stepped like any other call (see below). */
        tf->sepc += step || exec_refused(exec, tf, at) ? 4u : 0u;
        return true;
    }
    /* **Before the stale-translation retry**, because a copy-on-write page
     * is mapped and readable, so that check would see a mapping with the
     * rights the access wanted and retry for ever. */
    klock_tag(KLOCK_TAG_STEP + 0x11u); /* fault-path breadcrumbs: 0x11 COW .. 0x15 signal */
    began = timer_ns();
    if (resolve_copy_on_write(tf)) {
        time_a_fault(USPACE_FAULT_COPY_ON_WRITE, began);
        handled_faults++;
        trace_handled_fault(tf, "copy-on-write");
        return true;
    }
    /* **Before demand paging**, because both are faults on an address the
     * tables call absent and only the entry says which this is. The other
     * order would back a swapped page with a fresh zero page and lose it. */
    klock_tag(KLOCK_TAG_STEP + 0x12u);
    if (page_in_from_swap(tf)) {
        time_a_fault(USPACE_FAULT_FROM_SWAP, began);
        handled_faults++;
        trace_handled_fault(tf, "back from swap");
        return true;
    }
    klock_tag(KLOCK_TAG_STEP + 0x13u);
    if (back_on_demand(tf)) {
        time_a_fault(demand_was_a_file ? USPACE_FAULT_FILE_PAGE : USPACE_FAULT_FRESH_PAGE, began);
        handled_faults++;
        trace_handled_fault(tf, "demand paging");
        return true;
    }
    klock_tag(KLOCK_TAG_STEP + 0x14u);
    if (retry_after_stale_translation(tf)) {
        time_a_fault(USPACE_FAULT_STALE, began);
        handled_faults++;
        trace_handled_fault(tf, "stale translation");
        return true;
    }
    klock_tag(KLOCK_TAG_STEP + 0x15u);
    if (fault_becomes_a_signal(tf)) {
        return true;
    }
    /* A fault in user code is the process's problem, not the kernel's: it
     * stops, and the kernel carries on. Reporting it this way — rather than
     * panicking — is the whole difference between a user fault and a kernel
     * one. */
    /* **Which thread**, not just which process. With one thread the pid
     * said everything; with four harts running four of them, "a fault
     * happened somewhere in this program" is not something anyone can act
     * on — and the thread's own stack is usually the first thing to compare
     * the faulting address against. */
    /* **A fault whose pc is the kernel's is not a fault in user code**, and
     * saying so cost a session.
     *
     * This path is reached for any fault the handlers above did not resolve,
     * and it headed every one of them "fault in user code" — which is true
     * of almost all of them and badly false of the rest. A kernel that
     * faults fetching its own instruction prints a line blaming the program,
     * the board goes quiet, and the program looks as though it produced
     * nothing: `rc` exec'd and silent was that, not a userland bug. The
     * misreport is what made the two indistinguishable for a whole session.
     *
     * The test is the pc against the kernel's own load address, which is
     * where this kernel still lives — the bottom-half identity map the
     * roadmap wants to leave. A user program cannot execute there, so a pc
     * inside it is the kernel's. */
    bool from_the_kernel = (tf->sstatus & SSTATUS_SPP_BIT) != 0u; /* the trap came from supervisor mode */
    bool pc_is_the_kernels = pc_outside_user_space(tf->sepc) || from_the_kernel;
    if (pc_is_the_kernels) {
        kprintf("\nuspace: **the kernel itself faulted** — pc %016llx %s\n", (unsigned long long)tf->sepc,
                from_the_kernel ? "in supervisor mode (a call through a null or stale pointer, if the pc is low)"
                                : "is not user-executable memory");
    }
    kprintf("\nuspace: fault in %s (pid %u tid %llu, sp %016llx): %s at sepc %016llx, "
            "stval %016llx\n",
            pc_is_the_kernels ? "the kernel" : "user code",
            uspace_current() != NULL ? uspace_current()->pid : 0u,
            (unsigned long long)sched_current_tid(), (unsigned long long)tf->x[2],
            trap_cause_name(tf->scause), (unsigned long long)tf->sepc,
            (unsigned long long)tf->stval);
    /* **a0 and a1 with every fault, not only when asked.**
     *
     * They are the first two arguments of whatever was running, and in the
     * fault being chased here they are `argc` and `argv`: the difference
     * between "the kernel handed this program a null argv" and "the
     * arithmetic reaching that address came from somewhere else" is two
     * registers, and printing them only on request meant three boots went
     * by without them. */
    kprintf("uspace:   a0 %016llx a1 %016llx a2 %016llx\n", (unsigned long long)tf->x[10],
            (unsigned long long)tf->x[11], (unsigned long long)tf->x[12]);
    if (uspace_current() != NULL && !pc_is_the_kernels) {
        report_place("pc", uspace_current(), tf->sepc);
        report_code_at(tf->sepc);
        report_place("ra", uspace_current(), tf->x[1]);
        report_fault_address(uspace_current(), tf->stval);
        report_space_calls(uspace_current()->pid, tf->stval);
        report_space_lately(uspace_current(), tf->stval);
    }
    /* **What is at the entry stack pointer, now.**
     *
     * `p->stack_top` holds the stack pointer the process was started on —
     * the builder overwrites it with the block's base. Reading the first
     * word of that block at fault time says whether the `argc` the kernel
     * wrote is still there. Three measurements currently contradict each
     * other and one of them must be wrong; this is the one that reads the
     * same memory at a different time. */
    if (uspace_current() != NULL) {
        uint64_t argc_now = 0;
        virt_t entry_sp = uspace_current()->stack_top;
        if (uspace_copy_in(&argc_now, entry_sp, 8u) != KERR_OK) {
            kprintf("uspace:   entry sp %016llx is unreadable now\n",
                    (unsigned long long)entry_sp);
        } else {
            kprintf("uspace:   entry sp %016llx still holds argc %llu\n",
                    (unsigned long long)entry_sp, (unsigned long long)argc_now);
        }
    }
    /* The registers, when asked for. A faulting address alone says where the
     * program stopped but not what it was holding, and the difference
     * between "a pointer was null" and "a pointer was wrong" is the whole
     * diagnosis. */
    if (syscall_tracing_errors()) {
        trap_dump(tf);
    }
    {
        /* A fault nothing handled: killed by the signal it raised. */
        uint32_t signo = uspace_current() != NULL ? signal_of_fault(tf).signo : 0;
        uspace_exit(-(int64_t)(signo != 0 ? signo : SIGSEGV));
    }
    return true;
}

/* Enters user mode, and resumes here when the process stops.
 *
 * `uspace_enter` does not return — `sret` goes to user mode, and the kernel
 * is next entered through the trap vector with no memory of this function.
 * What comes back here is `uspace_leave`, called from the exit syscall,
 * which restores this function's own registers and stack: control reappears
 * on the line after the call, as if the process had returned. That is the
 * honest shape of it — the process did not return, the kernel resumed.
 *
 * Runs to 26 lines: one ordered handover (install the address space, go,
 * unwind), and splitting it would put the `satp` switch and the switch back
 * in different functions (Rule 11, Locking/lifetime). */
/* The kernel lock's two counters, when tracing.
 *
 * They are the one thing worth printing between processes: a ticket lock
 * whose `next` and `serving` have drifted apart will stop the machine the
 * next time a hart asks for it, and the gap says which side lost count. It
 * found the bug it exists for — one acquisition against two releases,
 * because the lock had been wired into the trap path after a program had
 * already run, so every syscall took the "no lock configured" path while
 * the scheduler still released one. */
static void report_lock_state(void) {
    uint32_t next = 0, serving = 0;
    uint64_t owner = 0;
    if (!sched_tracing()) {
        return;
    }
    klock_state(&next, &serving, &owner);
    kprintf("klock: next %u serving %u owner %llu%s\n", next, serving,
            (unsigned long long)owner, next == serving ? "" : " — THESE MUST MATCH");
}

int64_t uspace_run(struct uproc *p) {
    if (!p->built) {
        return KERR_INVAL;
    }
    struct trapframe first = {0};
    int rc;
    running = p;
    exited = false;
    exit_status = 0;
    trap_set_expected(on_user_trap);
    trap_set_user_return_hook(on_user_return);
    calls_at_start = syscall_count();
    klock_mark_program();
    __asm__ volatile("csrr %0, satp" : "=r"(kernel_satp_saved));
    /* The first thread's register set. `sstatus` carries SUM, because every
     * frame restored from here onwards inherits it — including a cloned
     * thread's, which is copied from its parent's. */
    first.sepc = p->entry;
    first.sstatus = SSTATUS_SUM;
    building = p;
    signal_reset();
    fd_reset();
    /* Descriptors 0, 1 and 2 before the program starts: a runtime checks
     * all three before it does anything else and aborts if one is missing. */
    if (fdobjects_open_console() != KERR_OK) {
        running = NULL;
        return KERR_NOMEM;
    }
    rc = sched_init(p, &first, p->stack_top, &p->main_tid);
    if (rc != KERR_OK) {
        running = NULL;
        return rc;
    }
    report_lock_state();
    (void)timer_add_tick_hook(sched_tick);
    /* Secondary harts may now join. They were waiting for exactly this,
     * because a hart with no process has nothing to claim. */
    sched_set_accepting(true);
    uspace_adopt_address_space(p);
    sched_run();
    /* **Stop accepting before waiting**, not after. A secondary hart that
     * sees `accepting` still set re-enters the scheduling loop, marks itself
     * joined, and leaves again the moment it reads `process_over` — so a
     * boot hart waiting for the count to reach zero can watch it bounce off
     * zero for ever. That is a livelock, and it is what a process ending
     * actually did until this line moved. */
    sched_set_accepting(false);
    /* Now wait for them to leave, before anything they might still be
     * standing on is freed — a kernel stack, or the page tables their own
     * `satp` still points at. */
    {
        /* Unbounded, because there is nothing better to do than wait — but
         * **not silent**. A hart that never leaves used to stop the machine
         * with no output of any kind, which is indistinguishable from a
         * board that has died; the report names it instead. The threshold is
         * in loop iterations rather than time because the clock is one of
         * the things that may have stopped. */
        uint64_t spins = 0;
        bool said = false;
        while (sched_joined_harts() > 0) {
            if (++spins > 200000000ull && !said) {
                said = true;
                kprintf("\nuspace: **harts have not left the scheduler**\n");
                sched_report_joined();
            }
        }
    }
    uspace_release_address_space();
    trap_set_expected(NULL);
    trap_set_user_return_hook(NULL);
    timer_remove_tick_hook(sched_tick);
    sched_shutdown();
    building = p;
    fd_reset();
    building = NULL;
    running = NULL;
    return exit_status;
}

/* The permissions a segment's flags ask for, as page-table bits. A segment
 * is always readable from user mode — a loadable segment the process cannot
 * read is not a thing a linker emits — and write and execute follow the
 * flags. */
static uint64_t prot_bits(uint32_t prot) {
    if (prot == 0) {
        return PTE_R | PTE_HELD; /* kept, and out of the program's reach */
    }
    return PTE_R | PTE_U | ((prot & PROT_WRITE) != 0 ? PTE_W : 0u) |
           ((prot & PROT_EXEC) != 0 ? PTE_X : 0u);
}

/* Records a loaded segment's pages as a region, so placement and `fork`
 * see the program's own text and data as taken.
 *
 * **A page two segments share** (the linker may put the end of one and the
 * start of the next together) is already in the earlier segment's region;
 * it gets the union of both rights there, as its mapping did, or a write to
 * the data half would be refused once `fork` made the page copy-on-write. */
static int record_segment(struct uproc *p, virt_t start, virt_t end, uint32_t prot) {
    const struct vma *shared = vma_find(&p->vmas, start);
    if (shared != NULL) {
        int rc = vma_protect(&p->vmas, start, start + PAGE_SIZE, shared->prot | prot);
        if (rc != KERR_OK) {
            return rc;
        }
        start += PAGE_SIZE;
    }
    return start < end ? vma_insert(&p->vmas, start, end, prot, 0u) : KERR_OK;
}

/* Maps and fills one segment, a page at a time.
 *
 * Page at a time because a segment's file bytes and its memory size differ:
 * the tail beyond `filesz` must read as zero, which is where a `.bss` comes
 * from. Allocating per page and zeroing it first makes that automatic
 * rather than a separate step that can be forgotten.
 *
 * Segments are **page-aligned down** on the way in: a linker is entitled to
 * start one part-way into a page, and two segments may share a page at
 * their boundary — so a page that is already mapped is filled rather than
 * mapped again. */
/* The part of the page at `va` that the file supplies, copied into its frame
 * (already zeroed, or shared with the previous segment); the rest — BSS, or
 * a gap before the segment starts — is left as it is.
 *
 * **One span a page, a word at a time.** It was a byte loop through a
 * `volatile` pointer with the file-range test on every byte: about 4,096
 * iterations a page, so loading a 3–8 MB Go program took 45–290 ms with the
 * kernel lock held. `/proc/klock` caught it as the longest hold of a boot
 * (196 ms, `execve`), and every interrupt waited behind it: pings at up to a
 * second while services started (2026-12-16, docs/STABILITY.md K2). */
static void fill_page_from_file(phys_t page, uint64_t va, const struct elf_load *l,
                                const uint8_t *image) {
    uint64_t file_end = l->vaddr + l->filesz;
    uint64_t lo = va > l->vaddr ? va : l->vaddr;
    uint64_t hi = va + PAGE_SIZE < file_end ? va + PAGE_SIZE : file_end;
    if (lo >= hi) {
        return; /* nothing of the file on this page */
    }
    copy_to_frames(page + (lo - va), image + l->offset + (lo - l->vaddr), hi - lo);
}

/* Every `LOAD_PAGES_A_HOLD` pages of a segment, the lock goes to whoever waits.
 * A big Go program's segments are thousands of pages, copied in one hold of
 * 33 ms, and every timed wake on the machine waited for it (plan K4). Between
 * two pages the table is whole and the program cannot run yet; nobody else
 * changes a process's table (reclaim takes only from the process that
 * faults), and `/proc` only reads it. */
#define LOAD_PAGES_A_HOLD 8u

static void let_others_in_now_and_then(uint64_t start, uint64_t va) {
    if (((va - start) / PAGE_SIZE) % LOAD_PAGES_A_HOLD == LOAD_PAGES_A_HOLD - 1u) {
        klock_let_others_in();
    }
}

/* **A program's code and constants are the file cache's own frames**
 * (2026-12-26), as a private mapping of the file has them (K5.2): `execve`
 * copied every page of every program, megabytes for a Go one, under the
 * kernel lock, and four shells starting commands in a loop kept the lock for
 * half of all time (a key took 0.2 s to show, 0.9 s at worst). A page is
 * shared when its segment may not be written, the page lies whole inside the
 * segment's part of the file, and the image is the cache's frames; every
 * other page (data, a segment's last page, a program read for this caller
 * alone) is a frame of the process's own, filled, as before. The cache's
 * frame is mapped without the write bit, so a later `mprotect` to writable
 * copies it first (`protected_bits`). `minikern.nosharepages` is the control. */
static bool share_file_pages = true;
static uint64_t exec_pages_shared;

uint64_t uspace_exec_pages_shared(void) {
    return exec_pages_shared;
}

static bool page_is_the_files(const struct elf_load *l, uint64_t va, const uint8_t *image) {
    bool congruent = ((l->offset ^ l->vaddr) & (PAGE_SIZE - 1u)) == 0;
    return share_file_pages && congruent && (l->prot & PROT_WRITE) == 0 && va >= l->vaddr &&
           va + PAGE_SIZE <= l->vaddr + l->filesz && filecache_frames(image);
}

/* The cache's frame mapped as one more user of it; false when it cannot be
 * (the caller then gives the page a frame of its own). */
static bool shares_the_files_page(struct uproc *p, const struct elf_load *l, uint64_t va, const uint8_t *image) {
    phys_t frame = 0, already = 0;
    uint64_t flags = 0, span = 0;
    if (!page_is_the_files(l, va, image) || pgtable_lookup(&p->pt, va, &already, &flags, &span)) {
        return false;
    }
    frame = filecache_frame(image + l->offset + (va - l->vaddr));
    if (frame == 0 || mem_share_page(frame) != KERR_OK) {
        return false;
    }
    if (pgtable_map(&p->pt, va, frame, PAGE_SIZE, prot_bits(l->prot)) != KERR_OK) {
        (void)mem_free_pages(frame, 1);
        return false;
    }
    exec_pages_shared++;
    return true;
}

/* A page two segments meet on that an earlier one took from the cache: the
 * later segment's bytes are about to be written into it, so it becomes a
 * frame of the process's own first, a copy. Gives the frame to fill. */
static int own_copy_of(struct uproc *p, uint64_t va, phys_t shared, phys_t *own) {
    int rc = mem_alloc_user_pages(1, 1, own);
    if (rc != KERR_OK) {
        return rc;
    }
    copy_to_frames(*own, (const uint8_t *)mmu_phys_to_virt(shared), PAGE_SIZE);
    (void)pgtable_unmap(&p->pt, va);
    (void)mem_free_pages(shared, 1);
    return KERR_OK;
}

/* One page of a segment as a frame of the process's own, filled from the
 * file. A page an earlier segment already put there is kept and its rights
 * widened to both segments', because one page cannot be read-only and
 * writable at once and the linker put them together. */
static int load_own_page(struct uproc *p, const struct elf_load *l, uint64_t va, const uint8_t *image) {
    phys_t page = 0;
    uint64_t have = 0, size = 0;
    int rc = KERR_OK;
    if (pgtable_lookup(&p->pt, va, &page, &have, &size)) {
        if (mem_page_shares(page) > 1u) {
            rc = own_copy_of(p, va, page, &page);
        } else {
            (void)pgtable_unmap(&p->pt, va);
        }
        rc = rc != KERR_OK ? rc : pgtable_map(&p->pt, va, page, PAGE_SIZE, have | prot_bits(l->prot));
    } else {
        rc = mem_alloc_user_pages(1, 1, &page);
        if (rc == KERR_OK) {
            zero_frames(page, PAGE_SIZE);
            rc = pgtable_map(&p->pt, va, page, PAGE_SIZE, prot_bits(l->prot));
        }
    }
    if (rc == KERR_OK) {
        fill_page_from_file(page, va, l, image);
    }
    return rc;
}

/* **Only the pages the file has anything for are loaded** (2026-12-26). A
 * segment's memory past its file part (`.bss`) reads as zero, and its whole
 * pages are left to their first touch, as an anonymous mapping's are: the
 * region is recorded, and a fault there gets a zeroed page. They were all
 * taken and zeroed at the `execve`: a Go program's 32 MiB of them, 8,282
 * pages and 69 ms with the kernel lock, for a `true` that touches a few
 * hundred. `minikern.eagerbss` is the way it was. */
static bool bss_ahead;

void uspace_bss_ahead(bool on) {
    bss_ahead = on;
}

static int load_segment(struct uproc *p, const struct elf_load *l, const uint8_t *image) {
    uint64_t start = l->vaddr & ~(PAGE_SIZE - 1u);
    uint64_t end = (l->vaddr + l->memsz + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    uint64_t filled = (l->vaddr + l->filesz + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    for (uint64_t va = start; va < (bss_ahead ? end : filled); va += PAGE_SIZE) {
        int rc = shares_the_files_page(p, l, va, image) ? KERR_OK : load_own_page(p, l, va, image);
        if (rc != KERR_OK) {
            return rc;
        }
        let_others_in_now_and_then(start, va);
    }
    return record_segment(p, start, end, l->prot);
}

/* The ISA letters of a U74, as Linux's AT_HWCAP gives them: bit 0 is `a`,
 * and so on for c, d, f, i and m. */
#define HWCAP_RV64GC 0x112du

/* Whether a program runs with rights the one that started it may not have,
 * which tells a libc not to trust its environment (LD_LIBRARY_PATH). */
static bool runs_elevated(const struct uproc *p) {
    return p->uid != p->euid || p->gid != p->egid;
}

/* The auxiliary vector. AT_PAGESZ and AT_RANDOM are the two no runtime can
 * do without; a dynamic loader starts from the rest: AT_BASE is where it was
 * put itself (0 with no loader), AT_PHDR and AT_ENTRY the program's, not its
 * own. The ids said 0 to everyone until 2026-12-19. */
static uint32_t build_auxv(const struct uproc *p, const struct elf_image *img, virt_t base,
                           struct auxv_pair *out) {
    const struct auxv_pair all[] = {
        {AT_HWCAP, HWCAP_RV64GC}, {AT_PAGESZ, PAGE_SIZE},    {AT_CLKTCK, 100},
        {AT_PHDR, img->phdr_vaddr}, {AT_PHENT, img->phent},  {AT_PHNUM, img->phnum},
        {AT_BASE, base},          {AT_FLAGS, 0},             {AT_ENTRY, img->entry},
        {AT_UID, p->uid},         {AT_EUID, p->euid},        {AT_GID, p->gid},
        {AT_EGID, p->egid},       {AT_SECURE, runs_elevated(p) ? 1u : 0u}, {AT_HWCAP2, 0},
        {AT_SYSINFO_EHDR, vdso_frames(&(phys_t){0}, &(phys_t){0}) ? vdso_at(p) : 0u},
    };
    uint32_t n = (uint32_t)(sizeof all / sizeof all[0]);
    _Static_assert(sizeof all / sizeof all[0] + 3u <= USTACK_MAX_AUXV, "room for the builder's own");
    for (uint32_t i = 0; i < n; i++) {
        out[i] = all[i];
    }
    return n;
}

/* Maps the kernel's signal-return trampoline into the process.
 *
 * Two instructions, `li a7, 139; ecall`, at a fixed address, read-execute
 * and reachable from user mode. It exists because a handler is an ordinary
 * function that returns, and on this architecture there is no address in the
 * request to return through: a runtime sets the `SA_RESTORER` flag but
 * leaves `sa_restorer` zero. Linux maps the same thing in its VDSO.
 *
 * Right below the stack, so it is nowhere near anything a program places
 * itself. */
static int map_signal_trampoline(struct uproc *p) {
    uint32_t bytes = 0;
    const uint8_t *code = signal_trampoline_code(&bytes);
    phys_t page = 0;
    int rc = mem_alloc_user_pages(1, 1, &page);
    if (rc != KERR_OK) {
        return rc;
    }
    zero_frames(page, PAGE_SIZE);
    copy_to_frames(page, code, bytes);
    return pgtable_map(&p->pt, p->trampoline, page, PAGE_SIZE, PTE_R | PTE_X | PTE_U);
}

/* ── the vDSO (kernel/vdso.h): two pages under the trampoline ─────────── */

/* Where the vDSO's image is in this process; its data page is the page
 * before. Derived from the trampoline, as that is from the stack: one slide. */
static virt_t vdso_at(const struct uproc *p) {
    return p->trampoline - PAGE_SIZE;
}

/* One of the machine's frames, mapped here as one more user of it. */
static int map_shared_frame(struct uproc *p, virt_t at, phys_t frame, uint64_t bits) {
    int rc = mem_share_page(frame);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = pgtable_map(&p->pt, at, frame, PAGE_SIZE, bits | PTE_U);
    if (rc != KERR_OK) {
        (void)mem_free_pages(frame, 1);
    }
    return rc;
}

/* The same two frames in every program, read-only: the kernel's page of
 * the clock, then the image that reads it. A program that makes its
 * mapping writable gets a copy of its own (`protected_bits`), as of any
 * frame it shares. */
static int map_vdso(struct uproc *p) {
    phys_t data = 0, image = 0;
    int rc;
    if (!vdso_frames(&data, &image)) {
        return KERR_OK;
    }
    rc = map_shared_frame(p, vdso_at(p) - PAGE_SIZE, data, PTE_R);
    return rc != KERR_OK ? rc : map_shared_frame(p, vdso_at(p), image, PTE_R | PTE_X);
}

static void record_fixed_regions(struct uproc *p);


uint64_t uspace_demand_pages(void) {
    return demand_pages;
}

uint32_t uspace_unrecorded_regions(void) {
    return unrecorded_regions;
}

/* The extra environment variable, copied because the command line it comes
 * from is not kept. */
static char extra_env[128];

void uspace_set_extra_env(const char *text, uint32_t len) {
    uint32_t i = 0;
    for (; text != NULL && i < len && i + 1u < sizeof extra_env; i++) {
        extra_env[i] = text[i];
    }
    extra_env[i] = '\0';
}

/* Builds the stack: the block is assembled in the page that will be the top
 * of the stack, then mapped. Assembling it in place would need the process's
 * address space to be loaded, which it is not yet. */
/* Set by the board when `minikern.execpatch` is given. */
static bool patch_entry_for_measurement;

void uspace_patch_entry_for_measurement(bool on) {
    patch_entry_for_measurement = on;
}

/* Writes words into a process's address space through its own page tables,
 * which is what makes this a measurement of the fetch rather than of the
 * loader: the bytes go in the same way the program's own code did. */
static int uspace_poke_user_words(struct uproc *p, uint64_t at, const uint32_t *words, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        phys_t page = 0;
        uint64_t flags = 0, size = 0;
        uint64_t va = at + (uint64_t)i * 4u;
        if (!pgtable_lookup(&p->pt, va & ~(PAGE_SIZE - 1u), &page, &flags, &size)) {
            return KERR_FAULT;
        }
        *(volatile uint32_t *)(frame_at(page) + (va & (PAGE_SIZE - 1u))) = words[i];
    }
    return KERR_OK;
}

static int build_start_state(struct uproc *p, const struct elf_image *img, virt_t base,
                             const char *path, const struct exec_vectors *v) {
    struct auxv_pair auxv[USTACK_MAX_AUXV];
    /* The kernel's own default, for a program it starts itself (`/init`).
     * Everything `execve` starts gets what its caller passed. */
    const char *defaults[3] = {"HOME=/", "PATH=/", extra_env};
    struct ustack_args args = {.argv = v->argv,
                               .argc = v->argc,
                               .envp = v->envp != NULL ? v->envp : defaults,
                               .envc = v->envp != NULL ? v->envc : (extra_env[0] != '\0' ? 3u : 2u),
                               .auxv = auxv,
                               .execfn = path};
    phys_t stack = 0;
    virt_t sp = 0;
    uint32_t used = 0;
    int rc;
    args.nauxv = build_auxv(p, img, base, auxv);
    random_fill(args.random, sizeof args.random);
    rc = mem_alloc_user_pages(USER_STACK_PAGES, 1, &stack);
    if (rc != KERR_OK) {
        return rc;
    }
    zero_frames(stack, USER_STACK_PAGES * PAGE_SIZE);
    /* The block lands at the very top of the stack, so it is built into the
     * last page's worth of the allocation. */
    rc = ustack_build((uint8_t *)frame_at(stack), USER_STACK_PAGES * PAGE_SIZE, p->stack_top,
                      &args, &sp, &used);
    if (rc != KERR_OK) {
        return rc;
    }
    for (uint32_t i = 0; rc == KERR_OK && i < USER_STACK_PAGES; i++) {
        rc = pgtable_map(&p->pt, p->stack_top - (uint64_t)(i + 1u) * PAGE_SIZE,
                         stack + (uint64_t)(USER_STACK_PAGES - 1u - i) * PAGE_SIZE, PAGE_SIZE,
                         PT_PROT_RW | PT_PROT_USER);
    }
    p->stack_top = sp;
    return rc;
}

int uspace_build_elf(struct uproc *p, const struct exec_files *files, const char *path) {
    const char *argv[1] = {path};
    const struct exec_vectors v = {.argv = argv, .argc = 1u};
    return uspace_build_elf_args(p, files, path, &v);
}

/* Copies a process name, terminated, within UPROC_NAME_MAX. */
static void copy_name(char to[UPROC_NAME_MAX], const char *from) {
    uint32_t i = 0;
    while (from[i] != '\0' && i + 1u < UPROC_NAME_MAX) {
        to[i] = from[i];
        i++;
    }
    to[i] = '\0';
}

/* copy_path copies a path, terminated, within 128 bytes (cwd, exe). */
static void copy_path(char to[128], const char *from) {
    uint32_t i = 0;
    while (from[i] != '\0' && i + 1u < 128u) {
        to[i] = from[i];
        i++;
    }
    to[i] = '\0';
}

/* exe_from_path is the absolute path of the program loaded from `path`:
 * itself when absolute, else joined to the working directory (a leading
 * "./" dropped). Too long to keep whole: empty, never a wrong path. */
static void exe_from_path(struct uproc *p, const char *path) {
    char joined[128];
    uint32_t n = 0;
    if (path[0] != '/') {
        path = (path[0] == '.' && path[1] == '/') ? path + 2 : path;
        for (uint32_t i = 0; p->cwd[1] != '\0' && p->cwd[i] != '\0' && n < sizeof joined; i++) {
            joined[n++] = p->cwd[i]; /* the root's "/" adds nothing: the join adds it */
        }
        if (n < sizeof joined) {
            joined[n++] = '/';
        }
    }
    for (uint32_t i = 0; path[i] != '\0' && n < sizeof joined; i++) {
        joined[n++] = path[i];
    }
    if (n >= sizeof joined) {
        p->exe[0] = '\0'; /* too long to keep whole: empty, never a wrong path */
        return;
    }
    joined[n] = '\0';
    copy_path(p->exe, joined);
}

/* The name a program at `path` runs under: its last component. */
static void name_from_path(char to[UPROC_NAME_MAX], const char *path) {
    const char *last = path;
    for (const char *c = path; *c != '\0'; c++) {
        last = c[0] == '/' && c[1] != '\0' ? c + 1 : last;
    }
    copy_name(to, last);
    for (uint32_t i = 0; to[i] != '\0'; i++) {
        to[i] = to[i] == '/' ? '\0' : to[i];
    }
}

static virt_t place_mapping(struct uproc *p, virt_t at, uint64_t pages, virt_t align);
static uint64_t slide(uint32_t limit_pages);

/* Clears the address space and what is derived from it, and nothing else.
 *
 * Zeroing the whole process here wiped its identity as well — `used` and
 * `pid` — so the next `uspace_alloc` handed the same slot out again and the
 * parent's descriptor table disappeared the moment it forked. A process slot
 * is reused, so the previous occupant's regions have to go too, and a region
 * that was reading from a file is a reference this process stops holding.
 *
 * The layout is chosen last: every mapping is placed relative to it, so this
 * is the one point where choosing is neither undone nor too late. */
static void start_afresh(struct uproc *p) {
    p->pt = (struct pgtable){0};
    p->entry = 0;
    p->stack_top = 0;
    p->trampoline = 0;
    p->mmap_floor = 0;
    p->brk = 0;
    p->brk_floor = 0;
    p->mmap_next = 0;
    p->main_tid = 0;
    p->built = false;
    p->shares_pt = false;
    drop_every_file(p);
    vma_clear(&p->vmas);
    choose_layout(p);
}

static int load_segments(struct uproc *p, const struct elf_image *img, const uint8_t *image) {
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < img->nloads; i++) {
        rc = load_segment(p, &img->loads[i], image);
    }
    return rc;
}

/* The program itself: where it asks to be, or at a place of its own when it
 * can run anywhere. */
static int load_program(struct uproc *p, const struct exec_files *files, struct elf_image *img) {
    int rc = elf_parse(files->image, files->bytes, USER_TOP, img);
    if (rc == KERR_OK && img->movable) {
        rc = elf_place(img, USER_PIE_BASE + slide(ASLR_PIE_PAGES), USER_TOP);
    }
    return rc != KERR_OK ? rc : load_segments(p, img, files->image);
}

/* The dynamic loader, among the mappings, where a library would go. *base is
 * where it was put and *entry where the program now starts: with it. One that
 * cannot be moved, or that names an interpreter of its own, is refused. */
static int load_interpreter(struct uproc *p, const struct exec_files *files, virt_t *base,
                            virt_t *entry) {
    struct elf_image img;
    virt_t low = 0;
    uint64_t span;
    int rc = elf_parse(files->interp, files->interp_bytes, USER_TOP, &img);
    if (rc != KERR_OK || !img.movable || img.interp_len != 0) {
        return rc != KERR_OK ? rc : KERR_NOEXEC;
    }
    span = elf_span(&img, &low);
    *base = place_mapping(p, 0, span / PAGE_SIZE, 0u);
    if (*base == 0) {
        return KERR_NOMEM;
    }
    *base -= low;
    rc = elf_place(&img, *base, USER_TOP);
    *entry = img.entry;
    return rc != KERR_OK ? rc : load_segments(p, &img, files->interp);
}

/* **A measurement of the instruction fetch itself** (`minikern.execpatch`),
 * which is the one thing no print can show: two words at the entry whose
 * failure names itself, `addi t0, zero, 0x7ad` then `ld t1, 0(t0)`. A hart
 * that fetches them faults loading 0x7ad, a number that appears nowhere
 * else. Behind a flag because it destroys the program it is measuring. */
static void patch_entry_if_asked(struct uproc *p, virt_t entry) {
    static const uint32_t words[2] = {0x7ad00293u, 0x0002b303u};
    if (patch_entry_for_measurement) {
        kprintf("exec-probe: entry %llx %s\n", (unsigned long long)entry,
                uspace_poke_user_words(p, entry, words, 2u) == KERR_OK
                    ? "patched to fault on 0x7ad"
                    : "could not be patched");
    }
}

/* The break: above the program's last segment, page-aligned, with a random
 * gap, and far below the first anonymous mapping, so that neither can grow
 * into the other. The floor moves with it, or `brk` could be wound back into
 * the gap and then into the image. */
static void set_the_break(struct uproc *p, const struct elf_image *img) {
    virt_t low = 0;
    uint64_t span = elf_span(img, &low);
    p->brk = low + span + slide(ASLR_BRK_PAGES);
    p->brk_floor = p->brk;
    p->mmap_next = p->mmap_floor;
}

/* Loads a program, and its dynamic loader when it has one. The stack and the
 * trampoline are recorded before the loader is placed, so that it cannot be
 * put on either. */
static int load_files(struct uproc *p, const struct exec_files *files, struct elf_image *img,
                      virt_t *base) {
    struct pt_mem mem = {.alloc = proc_alloc, .free = proc_free, .to_virt = proc_to_virt};
    int rc = pgtable_create(&p->pt, &mem);
    rc = rc != KERR_OK ? rc : load_program(p, files, img);
    if (rc != KERR_OK) {
        return rc;
    }
    record_fixed_regions(p);
    p->entry = img->entry;
    if (img->interp_len == 0) {
        return KERR_OK;
    }
    return files->interp == NULL ? KERR_NOEXEC : load_interpreter(p, files, base, &p->entry);
}

/* Builds a program's address space, and makes the instructions it wrote
 * visible to instruction fetch.
 *
 * **The thing a kernel that loads programs cannot do without, and this one
 * had nowhere.** `load_segment` writes a program's code with ordinary
 * stores, which land in the data path; on RISC-V an instruction fetch is
 * not required to see them until the fetching hart executes `fence.i`.
 * Nothing in this kernel ever did.
 *
 * It went unnoticed because the path that loads a program at boot does a
 * great deal between writing the code and running it — bringing up devices,
 * mounting a filesystem — and the lines are evicted on the way. `execve`
 * writes and enters immediately, so the stale lines are still there, and the
 * hart fetches whatever the previous program left at those addresses. That
 * reads as an address space which is provably correct in memory and in the
 * page tables, and which executes something else: a Go program faulting at
 * a fixed address inside a function it never called, and a six-instruction
 * assembly program producing no output and no fault at all.
 *
 * The data fence comes first and is not decoration: `fence.i` orders
 * instruction fetch against *completed* stores, so a store still in a
 * buffer would be missed by it.
 *
 * **On every hart** (`mmu_sync_code_everywhere`). It was this one only, and
 * a program that moved to another hart ran whatever that hart remembered of
 * the pages from their last owner: an illegal instruction or a wild store,
 * one run in six of a musl program between others (2026-12-19, the thread
 * stress of plan B2.9). Running one program again and again never shows it:
 * what is remembered is then the same. */
static int uspace_build_elf_args(struct uproc *p, const struct exec_files *files, const char *path,
                          const struct exec_vectors *v) {
    struct elf_image img;
    virt_t base = 0;
    int rc;
    klock_tag(KLOCK_TAG_STEP + 0x70u); /* exec's breadcrumbs: which step a long hold was in */
    start_afresh(p);
    klock_tag(KLOCK_TAG_STEP + 0x71u);
    rc = load_files(p, files, &img, &base);
    if (rc != KERR_OK) {
        return rc;
    }
    klock_tag(KLOCK_TAG_STEP + 0x72u);
    patch_entry_if_asked(p, p->entry);
    mmu_sync_code_everywhere();
    klock_tag(KLOCK_TAG_STEP + 0x73u);
    rc = build_start_state(p, &img, base, path, v);
    klock_tag(KLOCK_TAG_STEP + 0x74u);
    rc = rc != KERR_OK ? rc : map_signal_trampoline(p);
    rc = rc != KERR_OK ? rc : map_vdso(p);
    rc = rc != KERR_OK ? rc : share_kernel_mappings(&p->pt);
    klock_tag(KLOCK_TAG_STEP + 0x75u);
    if (rc != KERR_OK) {
        return rc;
    }
    p->built = true;
    name_from_path(p->name, path != NULL ? path : "");
    kobject_set_name(&p->object, p->name);
    exe_from_path(p, path != NULL ? path : "");
    set_the_break(p, &img);
    return KERR_OK;
}

int uspace_fork_shared(struct uproc *child, struct uproc *parent) {
    uint32_t pid = child->pid;
    /* **The one step here that can fail, done before anything changes.**
     * A child needs its own copies of its parent's filters — a struct
     * assignment would give them one allocation with two owners — and a
     * child that failed to inherit them must not run, because an
     * unconfined child of a sandboxed parent is the escape this feature
     * exists to prevent. Doing it first means the failure costs nothing to
     * undo: nothing has been set up, and in particular `built` is still
     * false, so no caller will try to tear down a page table this child
     * shares with its parent. */
    if (!seccomp_inherit(child, parent)) {
        return KERR_NOMEM;
    }
    /* Everything of the parent's except its identity and its threads. The
     * page tables are **shared, not copied**: that is what `vfork` is, and
     * it is why the parent must then be suspended. */
    child->pt = parent->pt;
    child->shares_pt = true;
    child->entry = parent->entry;
    child->stack_top = parent->stack_top;
    child->brk = parent->brk;
    child->brk_floor = parent->brk_floor;
    child->mmap_next = parent->mmap_next;
    /* **The layout is the parent's, not a fresh one.** A fork shares its
     * parent's address space contents, so a child with its own stack
     * address would be told its stack is somewhere the pages are not. */
    child->stack_top = parent->stack_top;
    child->trampoline = parent->trampoline;
    child->mmap_floor = parent->mmap_floor;
    child->built = true;
    child->pid = pid;
    child->parent_pid = parent->pid;
    child->pgid = parent->pgid;
    child->sid = parent->sid;
    child->uid = parent->uid;
    child->gid = parent->gid;
    child->euid = parent->euid;
    child->suid = parent->suid;
    child->egid = parent->egid;
    child->sgid = parent->sgid;
    child->desktop = parent->desktop;
    copy_name(child->name, parent->name);
    kobject_set_name(&child->object, child->name);
    copy_path(child->exe, parent->exe);
    child->exe_ino = parent->exe_ino, child->exe_size = parent->exe_size;
    /* Capabilities and the syscall filter both cross `fork` unchanged: a
     * child that lost its parent's confinement would be an escape, and one
     * that lost its capabilities could not do the work it was forked for. */
    child->caps = parent->caps;
    child->rlim_nofile_soft = parent->rlim_nofile_soft;
    child->rlim_nofile_hard = parent->rlim_nofile_hard;
    child->rlim_nproc_soft = parent->rlim_nproc_soft;
    child->rlim_nproc_hard = parent->rlim_nproc_hard;
    child->rlim_stack_soft = parent->rlim_stack_soft;
    child->rlim_stack_hard = parent->rlim_stack_hard;
    /* **The credential and the environment a child is born into.**
     *
     * Added together with the syscalls that set them, because this list is
     * exactly where such a field goes missing: a `chdir` a child did not
     * inherit, or a `umask` reset by a fork, is a setting that works until
     * something forks and then silently does not. The groups are the same
     * argument with a security edge — a child that lost its parent's
     * supplementary groups would quietly have *less* access, and one that
     * lost a *cleared* list would quietly have more. */
    child->umask = parent->umask;
    child->ngroups = parent->ngroups;
    for (uint32_t g = 0; g < PROC_MAX_GROUPS; g++) {
        child->groups[g] = parent->groups[g];
    }
    for (uint32_t c = 0; c < sizeof child->cwd; c++) {
        child->cwd[c] = parent->cwd[c];
    }

    for (uint32_t i = 0; i < SIG_COUNT; i++) {
        child->actions[i] = parent->actions[i];
    }
    return fd_copy_table(child, parent);
}

uint32_t uspace_pid_of(const struct uproc *p) {
    return p == NULL ? 0u : p->pid;
}

uint32_t uspace_pgid_of(const struct uproc *p) {
    return p == NULL ? 0u : p->pgid;
}

uint32_t uspace_sid_of(const struct uproc *p) {
    return p == NULL ? 0u : p->sid;
}

uint64_t uspace_rlimit_nofile(void) {
    const struct uproc *p = uspace_current();
    return p == NULL || p->rlim_nofile_soft == 0 ? ~0ull : p->rlim_nofile_soft;
}

uint64_t uspace_rlimit_nproc(void) {
    const struct uproc *p = uspace_current();
    return p == NULL || p->rlim_nproc_soft == 0 ? ~0ull : p->rlim_nproc_soft;
}

uint32_t uspace_count_by_uid(uint32_t uid) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        n += procs[i].used && !procs[i].zombie && procs[i].uid == uid ? 1u : 0u;
    }
    return n;
}

virt_t uspace_trampoline(void) {
    const struct uproc *p = uspace_current();
    /* The un-randomised address when there is no process, which only
     * happens before the first one is built: nothing can return through a
     * trampoline that has not been mapped. */
    return p == NULL ? SIGNAL_TRAMPOLINE : p->trampoline;
}

bool uspace_capable(uint32_t cap) {
    struct uproc *p = uspace_current();
    return p == NULL ? true : cap_in(p->caps.effective, cap);
}

uint32_t uspace_euid(void) {
    const struct uproc *p = uspace_current();
    return p == NULL ? 0u : p->euid;
}

uint32_t uspace_egid(void) {
    const struct uproc *p = uspace_current();
    return p == NULL ? 0u : p->egid;
}

uint32_t uspace_group_for(const struct uproc *p, uint32_t gid, uint32_t file_gid) {
    return p == NULL ? gid : access_group(gid, p->groups, p->ngroups, file_gid);
}

bool uspace_may_access(uint32_t file_uid, uint32_t file_gid, uint32_t mode, uint32_t want) {
    uint32_t group = uspace_group_for(uspace_current(), uspace_egid(), file_gid);
    /* The rule itself is pure and host-tested in `core/access.c`; what this
     * layer knows is who is asking. */
    /* **A capability, not a uid.** `CAP_DAC_OVERRIDE` is what overrides
     * the mode bits, and `CAP_DAC_READ_SEARCH` overrides them for reading
     * alone — which is the narrower privilege a backup program wants and
     * could never have while the exemption was spelled "uid == 0". Root
     * holds both by default, so nothing that worked before stops; a root
     * process that has dropped them is now refused, which is the point. */
    if (uspace_capable(CAP_DAC_OVERRIDE)) {
        return true;
    }
    if ((want & ~(uint32_t)ACCESS_READ) == 0u && uspace_capable(CAP_DAC_READ_SEARCH)) {
        return true;
    }
    return access_permitted_strict(uspace_euid(), group, file_uid, file_gid, mode, want);
}

/* Whether this process has claimed this signal for itself. */
static bool handler_installed(const struct uproc *p, uint32_t signo) {
    uint64_t h = p->actions[signo].sa_handler;
    return h != SIG_DFL && h != SIG_IGN;
}

/* Whether a signal **stops** a process when nothing has claimed it. */
static bool stops_by_default(uint32_t signo) {
    return signo == SIGTSTP || signo == SIGTTIN || signo == SIGTTOU;
}

void uspace_deliver_signal(struct uproc *p, uint32_t signo) {
    uspace_deliver_signal_from(p, signo, SIGNAL_FROM_KERNEL);
}

bool uspace_signal_is_for_process(const struct uproc *p, uint32_t signo) {
    return signo == SIGCONT || signo == SIGSTOP ||
           (stops_by_default(signo) && p->actions[signo].sa_handler == SIG_DFL);
}

void uspace_deliver_signal_from(struct uproc *p, uint32_t signo, struct sig_origin from) {
    if (signo == SIGCONT) {
        (void)sched_continue_process(p->pid);
        if (handler_installed(p, signo)) {
            (void)sched_raise_on_process(p->pid, signo, from);
        }
        return;
    }
    if (uspace_signal_is_for_process(p, signo)) {
        (void)sched_stop_process(p->pid);
        return;
    }
    (void)sched_raise_on_process(p->pid, signo, from);
}

static void raise_one(struct uproc *p, uint32_t signo) {
    uspace_deliver_signal(p, signo);
}

uint32_t uspace_signal_group(uint32_t pgid, uint32_t signo) {
    return uspace_for_each_in_group(pgid, raise_one, signo);
}

/* Every live process, or only group pgid's when pgid is not 0: the walk
 * both facades below share. */
static uint32_t for_each_live_in(uint32_t pgid, void (*fn)(struct uproc *p, uint32_t arg), uint32_t arg) {
    uint32_t n = 0;
    for (uint32_t i = 0; fn != NULL && i < PROC_MAX; i++) {
        if (procs[i].used && !procs[i].zombie && (pgid == 0 || procs[i].pgid == pgid)) {
            fn(&procs[i], arg);
            n++;
        }
    }
    return n;
}

uint32_t uspace_for_each_in_group(uint32_t pgid, void (*fn)(struct uproc *p, uint32_t arg),
                                  uint32_t arg) {
    return pgid == 0 ? 0u : for_each_live_in(pgid, fn, arg);
}

uint32_t uspace_for_each_live(void (*fn)(struct uproc *p, uint32_t arg), uint32_t arg) {
    return for_each_live_in(0, fn, arg);
}


uint32_t uspace_count_children(uint32_t parent_pid) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        n += procs[i].used && procs[i].parent_pid == parent_pid ? 1u : 0u;
    }
    return n;
}

void uspace_wait_for_vfork(struct uproc *child) {
    /* Waits on the child's own address, which whatever ends the borrowing
     * wakes: `uspace_exec` when it gives the child its own tables, and the
     * exit path when it does not get that far. A deadline so that a child
     * which somehow does neither costs a stall rather than the machine. */
    while (child->used && child->shares_pt && !child->zombie) {
        (void)sched_wait_on(child, timer_ns() + 1000000000ull);
    }
}

void uspace_expect_child(struct uproc *parent) {
    sched_wait_begin(parent);
}

void uspace_wait_for_child(struct uproc *parent) {
    (void)sched_wait_block(parent, timer_ns() + 1000000000ull);

}

/* Where an `execve` assembles the new address space before adopting it.
 *
 * Static, not a local: a `struct uproc` is two and a half kilobytes and the
 * frame-size guard refuses that on a stack — twice now, which is the guard
 * earning its place.
 *
 * **One per process slot, because the claim that justified a single one was
 * false.** It read: "an `execve` holds the kernel lock from beginning to end
 * and never sleeps, so two cannot overlap." It does sleep.
 * `sys_execve` calls `sched_await_siblings`, which waits on a channel with
 * `sched_wait_on` — and that releases the kernel lock. So two `execve`s
 * overlap whenever two threads exec at once, and they were sharing one
 * buffer: the second clobbered the first's half-built address space and the
 * first process faulted as soon as it was resumed.
 *
 * It took a userland to expose it. QuokkaOS's init starts a runlevel's
 * independent services in parallel, so two `os/exec` calls land together on
 * every boot; a shell running one program at a time never could. The
 * symptom was a Go program that ran perfectly when the kernel loaded it
 * directly and faulted when another Go program exec'd it — which is what
 * separated this from a dozen other theories.
 *
 * Sixteen slots at two and a half kilobytes is forty kilobytes, against
 * eight gigabytes of DRAM. Indexing by slot rather than taking a lock keeps
 * the property the original wanted — no allocation, no ordering to get
 * wrong — without resting on an invariant the code does not hold. */
static struct uproc exec_scratch[PROC_MAX];

/* The scratch belonging to one process.
 *
 * Indexed by its slot, which is its position in `procs`: a process has
 * exactly one, it cannot be exec'ing twice at once, and nothing else may
 * touch it. A pointer outside the table would be a caller error rather than
 * a case to handle, so it is asserted by falling back to slot zero — which
 * is wrong but bounded, where indexing off the end is neither. */
static struct uproc *scratch_for(const struct uproc *p) {
    uint64_t slot = (uint64_t)(p - procs);
    if (p < procs || slot >= PROC_MAX) {
        return &exec_scratch[0];
    }
    return &exec_scratch[slot];
}

/* Frees a set of page tables that belong to nobody, which is what the old
 * address space becomes once a new one has been adopted.
 *
 * The holder is the exec'ing process's own scratch, free once the new space
 * is adopted: a `struct uproc` on a stack is two and a half kilobytes, which
 * the frame guard refuses, and a process cannot exec twice at once. It was
 * one static holder for everybody, safe only while nothing in the free let
 * the lock go; a big image's free does now (`free_every_frame`, plan K4), and
 * a second `execve` would then have written over the first one's holder. */
static void free_tables(struct uproc *holder, struct pgtable *pt) {
    *holder = (struct uproc){.built = true};
    holder->pt = *pt;
    uspace_destroy(holder);
}

/* **Tables a `vfork` child still runs on are not freed under it**
 * (2026-12-26). The child borrows its parent's tables until it execs or
 * exits, and only the thread that forked waits for that: another thread's
 * `exit_group`, a signal that ends the process, or an `execve` freed the
 * tables at once, and the child's next fault walked freed memory with the
 * kernel lock held (`KLOCK STUCK`, the board gone: a Go shell killed in the
 * middle of starting a command). Whoever would free them waits for the
 * borrowers first, found by the table and not by the parent (an orphan's
 * parent is init by then). A borrower is between a fork and an exec, so the
 * wait is short; one that does not let go in two seconds keeps the tables,
 * and they are lost rather than freed. */
#define BORROWER_WAIT_LIMIT_NS 2000000000ull
static uint32_t borrower_waits, tables_left_to_borrowers;

static bool tables_are_borrowed(const uint64_t *root) {
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        const struct uproc *c = &procs[i];
        if (c->used && c->built && c->shares_pt && !c->zombie && c->pt.root == root) {
            return true;
        }
    }
    return false;
}

/* True when the tables under `root` may be freed: no `vfork` child runs
 * on them, at once or after the wait. */
static bool no_borrower_is_left(const uint64_t *root) {
    uint64_t until = timer_ns() + BORROWER_WAIT_LIMIT_NS;
    while (tables_are_borrowed(root) && timer_ns() < until) {
        sched_pause_in_exit();
        borrower_waits++;
    }
    if (!tables_are_borrowed(root)) {
        return true;
    }
    tables_left_to_borrowers++;
    kprintf("uspace: **a vfork child still runs on these tables; keeping them**\n");
    return false;
}

static bool is_exec_scratch(const struct uproc *p) {
    return p >= exec_scratch && p < exec_scratch + PROC_MAX;
}

/* Programs loaded by a successful exec since the boot, under the kernel
 * lock like the exec itself. */
static uint64_t programs_started;

uint64_t uspace_programs_started(void) {
    return programs_started;
}

int uspace_exec(struct uproc *p, const struct exec_files *files, const char *path,
                const struct exec_vectors *v) {
    struct pgtable old = p->pt;
    bool had_own = !p->shares_pt, lone;
    struct uproc *fresh = scratch_for(p);
    int rc;
    /* The new address space is built **beside** the old one, so a failure
     * here leaves the process exactly as it was. A program that handles a
     * failing `execve` is entitled to carry on. */
    /* `execve` replaces the image and keeps the identity — pid, parent,
     * group and session all survive it, which is what lets a shell put a
     * job in a group *before* exec'ing into it. */
    *fresh = (struct uproc){.pid = p->pid,
                            .parent_pid = p->parent_pid,
                            .pgid = p->pgid,
                            .sid = p->sid,
                            .uid = p->uid,
                            .gid = p->gid,
                            .euid = p->euid,
                            .suid = p->suid,
                            .egid = p->egid,
                            .sgid = p->sgid,
                            .rlim_nofile_soft = p->rlim_nofile_soft,
                            .rlim_nofile_hard = p->rlim_nofile_hard,
                            .rlim_nproc_soft = p->rlim_nproc_soft,
                            .rlim_nproc_hard = p->rlim_nproc_hard,
                            .rlim_stack_soft = p->rlim_stack_soft,
                            .rlim_stack_hard = p->rlim_stack_hard,
                            .used = true};
    rc = uspace_build_elf_args(fresh, files, path, v);
    if (rc != KERR_OK) {
        return rc;
    }
    programs_started++;
    lone = !had_own || no_borrower_is_left(old.root); /* before the old regions go: a borrower's faults read them */
    /* Now the swap. The descriptors stay, minus close-on-exec; the signal
     * handlers go, because they pointed into code that no longer exists;
     * the thread's own signal mask stays, which is what the ABI says. */
    p->pt = fresh->pt;
    copy_name(p->name, fresh->name);
    kobject_set_name(&p->object, p->name);
    copy_path(p->exe, fresh->exe);
    p->entry = fresh->entry;
    p->stack_top = fresh->stack_top;
    p->brk = fresh->brk;
    p->brk_floor = fresh->brk_floor;
    p->mmap_next = fresh->mmap_next;
    p->stack_top = fresh->stack_top;
    p->trampoline = fresh->trampoline;
    p->mmap_floor = fresh->mmap_floor;
    /* **The address-space record, which was being left behind.**
     *
     * Every other field of the new address space was adopted and this one
     * was not, so after an `execve` the process held the *new* page table
     * and the *old* program's list of regions. Everything that consults the
     * record then consults a map of a program that no longer exists: a
     * demand-paged fault is judged against regions that are gone, `mmap`
     * places into the dead program's gaps, and `fork` copies from it.
     *
     * The symptom was a program that ran perfectly when the kernel loaded
     * it directly and faulted when anything `execve`d it. Seven other
     * mechanisms were proposed and refuted first — the image, the stack,
     * the loader, the handlers, the tables, the trap return, thread
     * creation — because the fault looked like a Go runtime problem and
     * every exec on this board came from a Go runtime. A forty-line
     * assembly program with one thread and one `execve` reproduced it
     * identically, which is what finally pointed here: the parent's
     * threads had nothing to do with it. */
    if (had_own) {
        drop_every_file(p); /* what the old program had mapped; a borrower owns none */
    }
    vma_move(&p->vmas, &fresh->vmas);
    /* **The other two the field-by-field copy omitted.** The build path
     * writes eleven fields of the address space and this adopted nine, which
     * is the defect this whole block invites: a list of assignments has to
     * be kept in step with a function somewhere else, and nothing checks
     * that it is. `shares_pt` left stale tells the kernel a private page
     * table is borrowed, so the teardown of the *next* exec would decline to
     * free it; `main_tid` left stale names a thread that no longer exists. */
    p->shares_pt = fresh->shares_pt;
    p->main_tid = fresh->main_tid;
    /* **`umask`, the groups and the working directory survive an `execve`**,
     * which is what the ABI says and what makes them useful: a shell sets a
     * umask or does a `cd` and every program it then runs is meant to see
     * it. They are *not* in the seed above because that would state them
     * twice; they are left on `p` untouched, and this comment exists so the
     * next person does not "fix" it by adding them to the seed and then
     * zeroing them here. */
    p->built = true;
    p->shares_pt = false;
    /* **The capabilities are transformed here, on the process itself.**
     * What a program may do is a property of the program being run, not of
     * the process that asked for it, so this is the moment it changes — and
     * it has to be `p`, because the scratch above is thrown away and a
     * transformation applied there would simply be lost.
     *
     * The `seccomp` filters are *not* touched: they stay on `p` throughout,
     * which is what "survives execve" means. A sandbox a program could
     * escape by executing something else would not be one. */
    cap_after_exec(&p->caps, p->euid, seccomp_no_new_privs(p));
    fd_close_on_exec();
    signal_reset();
    /* **The new space is loaded before the old tables are freed.** Freeing
     * starts by taking the kernel's half out of them, so a hart still on them
     * lives on what its TLB remembers: the first translation it has to look up
     * is gone, its stack with it, and it faults for ever inside the trap
     * entry. It was the other way round, and worked by that luck, until a
     * program with more to free came along (a dynamic one, 2026-12-19). The
     * walk that frees reads tables through the kernel's own map of memory,
     * so it does not matter whose space is loaded. */
    uspace_adopt_address_space(p);
    if (had_own && lone) {
        free_tables(fresh, &old);
    }
    /* Whoever was waiting for this child to stop borrowing can go. */
    (void)sched_wake_on(p, SCHED_MAX_THREADS);
    return KERR_OK;
}

void uspace_restart_thread(struct trapframe *tf, const struct uproc *p) {
    /* A fresh register set: an execed program must not inherit anything
     * from what it replaced. Only `sstatus` is carried over, because it
     * holds the mode and the user-access bits rather than any of the old
     * program's state. */
    uint64_t sstatus = tf->sstatus;
    for (uint32_t i = 0; i < 32u; i++) {
        tf->x[i] = 0;
    }
    tf->sstatus = sstatus;
    tf->sepc = p->entry;
    tf->x[2] = p->stack_top;
    /* **What the program will read at its own stack pointer.**
     *
     * Everything else about this path has been measured and is right: the
     * block's words, `argc` as copied in, the limits. What has not been
     * compared between a kernel-loaded program and an exec'd one is the
     * *process's own view* — the block was dumped out of the physical page
     * the builder wrote, not read back through the page tables the program
     * will use. This reads the first word the way the program will. */
    {
        static uint32_t said;
        uint64_t argc_seen = 0;
        if (said < 4u) {
            said++;
            if (uspace_copy_in(&argc_seen, p->stack_top, 8u) != KERR_OK) {
                kprintf("exec-entry: sp %llx is NOT READABLE by the process\n",
                        (unsigned long long)p->stack_top);
            } else {
                /* **Is the stack writable?** Go's `rt0_go` saves `argc` and
                 * `argv` below the stack pointer and reloads them before
                 * calling `args`, so a stack that reads but does not write
                 * hands `sysargs` a zero `argc` and a nil `argv` — which is
                 * exactly what the fault shows. A magic word written and
                 * read back below the block answers it; the block itself is
                 * left alone. */
                uint64_t magic = 0x5151515151515151ull;
                uint64_t back = 0;
                bool wrote = uspace_copy_out(p->stack_top - 32u, &magic, 8u) == KERR_OK;
                bool read = uspace_copy_in(&back, p->stack_top - 32u, 8u) == KERR_OK;
                kprintf("exec-entry: sstatus %llx satp-want %llx\n",
                        (unsigned long long)tf->sstatus,
                        (unsigned long long)pgtable_satp(&p->pt, 1));
                kprintf("exec-entry: sp %llx argc %llu entry %llx; stack write %s, read back %llx\n",
                        (unsigned long long)p->stack_top, (unsigned long long)argc_seen,
                        (unsigned long long)p->entry, wrote ? "ok" : "REFUSED",
                        read ? (unsigned long long)back : 0ull);
            }
        }
    }
}

uint64_t uspace_stale_faults(void) {
    return stale_faults;
}

uint64_t uspace_syscalls(void) {
    /* **This process's** calls, not the kernel's total. The table counts
     * cumulatively, which is what a kernel wants; a process's own count is
     * the difference since it started, and conflating the two makes the
     * second process on a machine report the first one's work as well. */
    return syscall_count() - calls_at_start;
}

/* Whether every page of a range carries the given rights in the running
 * process's table. A zero-length range is vacuously fine, which matters
 * because a caller may legitimately pass one. */
/* Makes a page present if the process is entitled to it.
 *
 * **The interaction demand paging creates, and the reason it is here.** The
 * kernel validates a user pointer by walking the process's page tables,
 * which is the only honest test of "may this be touched". Once mappings are
 * backed lazily, a buffer the program has not written to yet has no entry —
 * so a perfectly valid pointer reads as `EFAULT`, and the first thing that
 * happened was a socket read failing with "bad address" into a freshly
 * allocated buffer.
 *
 * So the validator does what the fault handler would: if the address is
 * inside a region with the rights being asked for, back it now. That makes
 * "may the process touch this" and "will a touch succeed" the same
 * question, which is what every caller already assumed.
 *
 * It backs rather than merely permitting, because the kernel is about to
 * write through the pointer itself and a kernel fault is a panic. A program
 * touching the page would have taken an ordinary fault; the kernel cannot.
 */
static bool make_present(struct uproc *p, virt_t va, uint64_t want) {
    const struct vma *region = vma_find(&p->vmas, va);
    uint32_t need;
    if (region == NULL || region->prot == 0) {
        return false;
    }
    /* The page-table bit asked for, as the region's rights spell it. */
    need = (want & PTE_W) != 0 ? PROT_WRITE : ((want & PTE_X) != 0 ? PROT_EXEC : PROT_READ);
    if ((region->prot & need) == 0) {
        return false;
    }
    if (back_for_region(p, region, va) != KERR_OK) {
        return false;
    }
    demand_pages++;
    published_addition();
    return true;
}

static bool range_has(virt_t at, uint32_t n, uint64_t want) {
    /* **The calling process's** tables, not the root program's. They were
     * the same thing while there was one process; with a child they are not,
     * and checking the wrong ones would either refuse a valid pointer or —
     * worse — accept one that is only valid in another address space. */
    const struct uproc *p = uspace_current();
    if (n == 0) {
        return true;
    }
    if (p == NULL || at == 0 || at >= USER_TOP || n > USER_TOP - at) {
        /* **Which branch, and for what address.**
         *
         * A `wait4` that answers EFAULT for an ordinary stack address is
         * either a bad pointer or a bad check, and the two want opposite
         * work. Said a few times and then never again, because a program
         * that passes bad pointers deliberately — the hostile-argument
         * self-test — would otherwise flood it. */
        static uint32_t said;
        if (said < 4u) {
            said++;
            kprintf("copyrange: refused %p n %u want %llx: %s\n", (void *)(uintptr_t)at, n,
                    (unsigned long long)want,
                    p == NULL ? "no process"
                              : at == 0 ? "null"
                                        : at >= USER_TOP ? "at or past USER_TOP" : "length wraps");
        }
        return false;
    }
    for (virt_t va = at & ~(PAGE_SIZE - 1u); va < at + n; va += PAGE_SIZE) {
        phys_t phys = 0;
        uint64_t flags = 0, size = 0;
        if (!pgtable_lookup(&p->pt, va, &phys, &flags, &size)) {
            /* Not mapped: either a page this process is entitled to and has
             * not touched, or an address it has no claim on. The region
             * record is what tells them apart. */
            if (!make_present((struct uproc *)p, va, want)) {
                static uint32_t said;
                if (said < 4u) {
                    said++;
                    kprintf("copyback: %p could not be backed for want %llx\n",
                            (void *)(uintptr_t)va, (unsigned long long)want);
                }
                return false;
            }
            if (!pgtable_lookup(&p->pt, va, &phys, &flags, &size)) {
                return false;
            }
        }
        /* **A page left read-only by `fork` is one this process has not
         * written yet, not one it may not write.**
         *
         * Copy-on-write clears `PTE_W` in both processes, so a present,
         * user, read-only page is the *ordinary* state of a stack page just
         * after a fork. Refusing it here reported EFAULT for a perfectly
         * good pointer, and the call it broke is the one a parent makes
         * first: `wait4(pid, &status, ...)` writes the status through a
         * pointer that is almost always on that very page. A Go init built
         * on it looked as though its waits never returned.
         *
         * A store fault would have resolved this; the check has to resolve
         * it too, or the kernel's answer depends on whether the program
         * reached the page through an instruction or through a syscall.
         * `uspace_break_cow` returns false when the page is not
         * copy-on-write, so a genuine permission refusal still refuses. */
        if ((want & PTE_W) != 0 && (flags & PTE_W) == 0 && (flags & PTE_U) != 0 &&
            (flags & PTE_COW) != 0) {
            if (!uspace_break_cow((struct uproc *)p, va) ||
                !pgtable_lookup(&p->pt, va, &phys, &flags, &size)) {
                return false;
            }
        }
        if ((flags & want) != want || (flags & PTE_U) == 0) {
            return false;
        }
    }
    return true;
}

bool uspace_can_read(virt_t at, uint32_t n) {
    return range_has(at, n, PTE_R);
}

bool uspace_can_write(virt_t at, uint32_t n) {
    return range_has(at, n, PTE_W);
}

/* **Between a program's memory and the kernel's, a word at a time.** Every
 * `read`, `write`, `send` and `recv` goes through this; a byte at a time it
 * was eight loads and stores where one does, and megabytes of a file took
 * milliseconds with the kernel lock held. Whole aligned words only (the U74
 * has no unaligned access of its own), so two ends that are not aligned
 * alike are still copied by bytes. Volatile, as the bytes were: the
 * program's memory is another party's. */
typedef uint64_t __attribute__((may_alias)) user_word_t;

/* **Two ends that are not aligned alike** (2027-01-02), as `memcpy` has it in lib/kmem.c: the destination
 * brought to a word's boundary, then each of its words put together from the two aligned source words it
 * lies across. A program's buffer is wherever its stack or its allocator put it: a `char buf[4096]` on a
 * stack was read into a byte at a time, 3,900 cycles where the aligned copy is 1,100 to 2,000, and that was
 * most of what a page read cost. An aligned source word is read whole though only part of it is wanted: it
 * holds a byte of the source, so it is on a page the source is on. How many bytes were copied. */
static uint32_t copy_across_words(volatile uint8_t *to, const volatile uint8_t *from, uint32_t n) {
    const volatile user_word_t *in;
    uint64_t low, high;
    uint32_t i = 0, shift;
    for (; i < n && ((uintptr_t)(to + i) & 7u) != 0; i++) {
        to[i] = from[i];
    }
    shift = (uint32_t)((uintptr_t)(from + i) & 7u) * 8u;
    if (shift == 0u || n - i < 16u) {
        return i;
    }
    in = (const volatile user_word_t *)(const void *)(from + i - shift / 8u);
    low = *in++;
    for (; n - i >= 16u; i += 8u) { /* sixteen bytes of room: the second word read lies inside the source */
        high = *in++;
        *(volatile user_word_t *)(void *)(to + i) = (low >> shift) | (high << (64u - shift));
        low = high;
    }
    return i;
}

static void copy_between(volatile uint8_t *to, const volatile uint8_t *from, uint32_t n) {
    uint32_t i = 0;
    if ((((uintptr_t)to ^ (uintptr_t)from) & 7u) != 0 && n >= 32u) {
        i = copy_across_words(to, from, n);
    }
    if ((((uintptr_t)(to + i) ^ (uintptr_t)(from + i)) & 7u) == 0) {
        for (; i < n && ((uintptr_t)(to + i) & 7u) != 0; i++) {
            to[i] = from[i];
        }
        for (; i + 32u <= n; i += 32u) { /* four words a turn: the loads first, so none waits for a store */
            const volatile user_word_t *in = (const volatile user_word_t *)(const void *)(from + i);
            volatile user_word_t *out = (volatile user_word_t *)(void *)(to + i);
            uint64_t a = in[0], b = in[1], c = in[2], d = in[3];
            out[0] = a, out[1] = b, out[2] = c, out[3] = d;
        }
        for (; i + 8u <= n; i += 8u) {
            *(volatile user_word_t *)(void *)(to + i) = *(const volatile user_word_t *)(const void *)(from + i);
        }
    }
    for (; i < n; i++) {
        to[i] = from[i];
    }
}

int uspace_copy_in(void *to, virt_t from, uint32_t n) {
    if (!uspace_can_read(from, n)) {
        return KERR_FAULT;
    }
    copy_between(to, (const volatile uint8_t *)(uintptr_t)from, n);
    return KERR_OK;
}

/* A string from the program, its end included: the pages it lies in are asked about once each, not once for
 * every byte (the Firefox investigation, 2027-01-01: a path of 27 letters was 27 walks of the page tables,
 * and an `open` copies its path in three times). */
int uspace_copy_in_string(char *to, virt_t from, uint32_t room) {
    uint32_t i = 0;
    while (i < room) {
        uint32_t in_page = PAGE_SIZE - (uint32_t)((from + i) & (PAGE_SIZE - 1u));
        uint32_t most = room - i < in_page ? room - i : in_page;
        const volatile uint8_t *at = (const volatile uint8_t *)(uintptr_t)(from + i);
        if (!uspace_can_read(from + i, most)) {
            return KERR_FAULT;
        }
        for (uint32_t k = 0; k < most; k++, i++) {
            to[i] = (char)at[k];
            if (to[i] == '\0') {
                return KERR_OK;
            }
        }
    }
    return KERR_NAMETOOLONG;
}

void uspace_copy_out_ready(virt_t to, const void *from, uint32_t n) {
    copy_between((volatile uint8_t *)(uintptr_t)to, from, n);
}

int uspace_copy_out(virt_t to, const void *from, uint32_t n) {
    if (!uspace_can_write(to, n)) {
        return KERR_FAULT;
    }
    copy_between((volatile uint8_t *)(uintptr_t)to, from, n);
    return KERR_OK;
}

/* **Address randomisation**, and the one place it is decided.
 *
 * On by default. `minikern.noaslr` turns it off, which exists because a
 * fixed layout is what makes a crash address mean the same thing twice —
 * and the first thing anybody debugging a fault wants is to compare two
 * runs. A switch is honest about that; quietly randomising and leaving no
 * way back would make this kernel harder to work on than it needs to be.
 */
static bool aslr_on = true;

void uspace_set_aslr(bool on) {
    aslr_on = on;
}

/* A random count of pages, `0 .. limit - 1`.
 *
 * Whole pages, because a shift that was not page-aligned would misalign
 * every mapping made relative to it — and the one that matters is the
 * stack, whose alignment the ABI fixes. The modulo is biased for a limit
 * that is not a power of two, which is of no consequence here: a few
 * addresses being marginally likelier does not help anybody guess one, and
 * both limits are powers of two anyway. */
static uint64_t slide(uint32_t limit_pages) {
    uint64_t r = 0;
    if (!aslr_on || limit_pages == 0u) {
        return 0;
    }
    random_fill(&r, sizeof r);
    return (r % limit_pages) * PAGE_SIZE;
}

/* Gives a process its layout. Called wherever an address space is built,
 * which is the only place the three are allowed to be chosen — a second
 * caller choosing them again would move the stack out from under a process
 * that had already been told where it is. */
#define ASLR_LINES 8u
static uint32_t aslr_lines;

static void choose_layout(struct uproc *p) {
    p->stack_top = USER_STACK_TOP - slide(ASLR_STACK_PAGES);
    /* **Reported, because one process cannot test its own randomness.** A
     * program that printed its addresses and asserted they looked random
     * would be claiming something unfalsifiable from the inside; the claim
     * is that two runs differ, and only something outside a run can make
     * it. The first `ASLR_LINES` address spaces of a boot: it was every one,
     * "a handful per boot" until programs were started all day, and a line
     * is ~5 ms of the kernel lock on the console (plan K4). The suite and
     * KDL's test read the first ones. */
    /* **Derived from the stack it protects, not randomised separately.**
     * Two independent slides could put the trampoline inside the stack,
     * which is the collision this address has already had once. */
    p->trampoline = p->stack_top - (uint64_t)(USER_STACK_LIMIT_PAGES + 1u) * PAGE_SIZE;
    p->mmap_floor = USER_MMAP_BASE + slide(ASLR_MMAP_PAGES);
    if (aslr_lines < ASLR_LINES) {
        aslr_lines++;
        kprintf("aslr: stack %llx, mmap floor %llx, trampoline %llx%s\n",
                (unsigned long long)p->stack_top, (unsigned long long)p->mmap_floor,
                (unsigned long long)p->trampoline, aslr_on ? "" : " (randomisation off)");
    }
}

/* An id for a new process. With none left the count starts again, so the
 * next one is init and is process 1. */
static uint32_t new_pid(void) {
    bool any = false;
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        any = any || procs[i].used;
    }
    if (!any) {
        sched_restart_ids();
    }
    processes_created++;
    return (uint32_t)sched_new_id();
}

/* The umask of a process nobody forked, init's, as Linux starts it. With 0
 * there, every directory a program made came out writable by everyone: few
 * programs set one, trusting whoever started them. */
#define FIRST_UMASK 022u

struct uproc *uspace_alloc(void) {
    free_the_unwanted();
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (!procs[i].used) {
            uint32_t pid = new_pid();
            procs[i] = (struct uproc){
                .used = true, .pid = pid, .started_ns = timer_ns(), .umask = FIRST_UMASK};
            pids[i] = pid;
            (void)kobject_register(&procs[i].object, KOBJ_PROCESS, pid, "");
            /* **The sets come from the uid, once, here.** A process whose
             * capabilities were left zero would be a root process that
             * could do nothing, and the first one has to be able to read
             * its own filesystem for the machine to boot at all. */
            cap_sets_init(&procs[i].caps, procs[i].uid);
            /* **Its own group and session leader**, which is what makes the
             * first process one without a special case: a group of one is
             * still a group, and `setpgid`/`setsid` then move it the same
             * way they move anything else. A fork inherits both. */
            procs[i].pgid = pid;
            procs[i].sid = pid;
            return &procs[i];
        }
    }
    return NULL;
}

/* A child's time becomes its parent's "children" when it is waited for,
 * with what it had from its own. */
static void give_time_to_parent(const struct uproc *p) {
    struct uproc *parent = uspace_by_pid(p->parent_pid);
    uint64_t user = uspace_user_ns(p);
    if (parent == NULL || !p->zombie) {
        return;
    }
    user = user < p->cpu_ns ? user : p->cpu_ns;
    parent->children_user_ns += user + p->children_user_ns;
    parent->children_sys_ns += p->cpu_ns - user + p->children_sys_ns;
}

void uspace_release(struct uproc *p) {
    if (p != NULL) {
        give_time_to_parent(p);
        fd_release_table(p); /* one that never ran to exit (a failed fork) */
        pids[p - procs] = 0;
        kobject_unregister(&p->object);
        vma_clear(&p->vmas);
        *p = (struct uproc){0};
    }
}

struct uproc *uspace_by_pid(uint32_t pid) {
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (pids[i] == pid && pid != 0) {
            return &procs[i];
        }
    }
    return NULL;
}

uint32_t uspace_pid_at(uint32_t index) {
    if (index >= PROC_MAX) {
        return UINT32_MAX;
    }
    return pids[index];
}

uint32_t uspace_processes_created(void) {
    return processes_created;
}

/* Walked a region at a time and a leaf at a time: a 2 MiB leaf counts once,
 * whole, and the walk steps past it. */
void uspace_charge_user_time(uint64_t ns) {
    struct uproc *p = uspace_current();
    if (p != NULL) {
        __atomic_add_fetch(&p->user_ns, ns, __ATOMIC_RELAXED);
    }
}

uint64_t uspace_user_ns(const struct uproc *p) {
    return p != NULL ? __atomic_load_n(&p->user_ns, __ATOMIC_RELAXED) : 0u;
}

static int add_this_leaf(void *ctx, virt_t va, phys_t pa, uint64_t prot, uint64_t size) {
    uint64_t *bytes = ctx;
    (void)va;
    (void)pa;
    (void)prot;
    *bytes += size < PAGE_SIZE ? PAGE_SIZE : size;
    return KERR_OK;
}

/* What the tables map, leaf by leaf: empty subtrees are passed over whole.
 * It looked up every page of every region from the root, and a Go program's
 * regions are mostly reserved and untouched: 26 ms a process, under the
 * kernel lock, each time statsd read /proc/ps/by-pid/N/memory_bytes (E2.2).
 * It counts the loader's text and data too, which the regions do not list. */
uint64_t uspace_resident_bytes(const struct uproc *p) {
    uint64_t bytes = 0;
    if (p != NULL && p->built) {
        (void)pgtable_for_each_leaf(&p->pt, USER_TOP, add_this_leaf, &bytes);
    }
    return bytes;
}

uint32_t uspace_open_fds(const struct uproc *p) {
    uint32_t n = 0;
    for (uint32_t i = 0; p != NULL && i < FD_MAX; i++) {
        n += p->fds[i] != NULL ? 1u : 0u;
    }
    return n;
}

/* **How a child ended, in the form `wait4` and `waitid` report.** A death by
 * signal is recorded as minus the signal (`uspace_exit(-signo)`) and an exit
 * as its low byte. They were reported alike — a child killed by SIGSEGV read
 * as `WIFEXITED` with code 245 — so a shell, or Go's `os/exec`, could not
 * tell a crash from an exit. */
bool uspace_was_killed(const struct uproc *child) {
    return child->status < 0;
}

uint32_t uspace_ending(const struct uproc *child) {
    return uspace_was_killed(child) ? (uint32_t)(-child->status) & 0x7fu
                                   : (uint32_t)child->status & 0xffu;
}

/* Whether a parent wants no zombies: it ignores SIGCHLD on purpose, or says
 * so with SA_NOCLDWAIT. The default, which also does nothing, keeps them. */
static bool wants_no_zombies(const struct uproc *parent) {
    const struct user_sigaction *a = &parent->actions[SIGCHLD];
    return a->sa_handler == SIG_IGN || (a->sa_flags & SA_NOCLDWAIT) != 0;
}

/* The SIGCHLD a parent gets, or whatever its `clone` asked for.
 *
 * **Not when the child calls exit, but when it can be reaped**: a handler
 * answers with `waitpid(WNOHANG)`, and told a moment too early it would find
 * nothing and never be told again. Nothing sent it at all until 2026-12-19:
 * Go waits in `waitid`, so only a C program could notice. */
static void tell_the_parent(struct uproc *p, struct uproc *parent) {
    struct sig_origin from = {.code = uspace_was_killed(p) ? CLD_KILLED : CLD_EXITED,
                              .status = (int32_t)uspace_ending(p),
                              .value = p->pid | (uint64_t)p->uid << 32};
    if (p->exit_signal != 0) {
        uspace_deliver_signal_from(parent, p->exit_signal, from);
    }
}

void uspace_became_reapable(struct uproc *p) {
    struct uproc *parent = uspace_by_pid(p->parent_pid);
    if (parent == NULL || parent->zombie) {
        return;
    }
    tell_the_parent(p, parent);
    if (wants_no_zombies(parent)) {
        p->unwanted = true;
        p->parent_pid = 0; /* so that a `wait` for it answers ECHILD */
    }
    (void)sched_wake_on(parent, SCHED_MAX_THREADS);
}

/* Frees the ended processes nobody will wait for. Not where they end: that
 * is the scheduler's own ground, and freeing one closes files. */
static void free_the_unwanted(void) {
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (procs[i].used && procs[i].unwanted && sched_threads_of(&procs[i]) == 0) {
            uspace_destroy(&procs[i]);
            uspace_release(&procs[i]);
        }
    }
}

struct uproc *uspace_reapable_child(uint32_t parent_pid) {
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        if (procs[i].used && procs[i].zombie && procs[i].parent_pid == parent_pid &&
            sched_threads_of(&procs[i]) == 0) {
            return &procs[i];
        }
    }
    return NULL;
}

struct uproc *uspace_current(void) {
    /* The running thread's process, which is the honest answer once there is
     * more than one. `building` covers the window in which a process is
     * being set up and has no thread yet — its descriptor table is opened
     * and its signals reset before its first thread exists. */
    struct uproc *p = sched_current_proc();
    return p != NULL ? p : building;
}

static uint32_t orphans_given; /* children handed to init when their parent exited */
static uint32_t late_siblings; /* exits that found a sibling alive and unmarked after ending them (K18) */

/* Ends every other thread of `me` and waits for them; returns how many are
 * still in the way (then the address space must not be freed).
 *
 * **Checked again after the wait, and repeated**: a thread alive and not
 * marked to end after `sched_end_siblings` is one the exit missed, and
 * freeing the tables under it is the load test's hang — the scheduler's
 * guard caught one on 2026-12-16 ("REFUSED … told_to_end 0 holds 1", a
 * writer queued on the root's lock), and refusing it leaked its place in
 * that queue. Each one found is named on the console, so how it arose is
 * evidence rather than a guess (docs/STABILITY.md K18). */
static uint32_t end_every_sibling(struct uproc *me) {
    uint32_t left = 0;
    for (uint32_t round = 0; round < 8u; round++) {
        (void)sched_end_siblings(me);
        left = sched_await_siblings(me);
        if (sched_unended_siblings(me, false) == 0) {
            return left;
        }
        late_siblings++;
        (void)sched_unended_siblings(me, late_siblings <= 8u);
    }
    return left + sched_unended_siblings(me, false);
}

uint32_t uspace_late_siblings(void) {
    return late_siblings;
}

/* **An orphan goes to init (pid 1)**, which reaps any child with `wait4(-1)`.
 * Nothing did this: a process whose parent had already gone stayed a zombie
 * for ever — the 2026-12-16 load test killed SSH sessions mid-command and
 * left their programs' zombies naming dead parents, each holding one of
 * PROC_MAX slots (docs/STABILITY.md K16). Init is woken when one is already
 * reapable; a live one is reaped by its own exit's wake, which now names
 * init as the parent. */
static void give_children_to_init(const struct uproc *me) {
    struct uproc *init = uspace_by_pid(1u);
    bool reapable = false;
    if (init == NULL || init == me) {
        return;
    }
    for (uint32_t i = 0; i < PROC_MAX; i++) {
        struct uproc *c = &procs[i];
        if (c->used && c != me && c->parent_pid == me->pid) {
            c->parent_pid = 1u;
            c->exit_signal = SIGCHLD;
            orphans_given++;
            reapable |= c->zombie;
        }
    }
    if (reapable) {
        (void)sched_wake_on(init, SCHED_MAX_THREADS);
    }
}

uint32_t uspace_orphans_given(void) {
    return orphans_given;
}

void uspace_exit(int64_t status) {
    struct uproc *me = uspace_current();
    bool is_root = me == NULL || me == running;
    uint32_t left = 0;
    if (is_root) {
        /* The program the kernel started. Its status is what `uspace_run`
         * returns, and its ending stops the harts' loops. */
        exit_status = status;
        exited = true;
    } else {
        /* A child. It becomes a **zombie**: the slot and the status stay
         * until its parent reaps them, because a parent is entitled to ask
         * what happened to a child that has already finished. Its address
         * space goes now, unless it was borrowing its parent's. */
        /* **Said once per process, because a parent that never returns
         * from `wait` leaves two possibilities**: the child did not exit,
         * or its exit was not recorded. One line separates them, and the
         * case being chased — a program that printed everything it was
         * asked to and then was never reaped — needs exactly that. */
        {
            static uint32_t said;
            if (said < 8u) {
                said++;
                kprintf("exit: pid %u exited %lld; parent %u is waiting\n", me->pid,
                        (long long)status, me->parent_pid);
            }
        }
        me->status = status;
        me->zombie = true;
        me->exited_ns = timer_ns();
        me->exited_by = sched_current_tid();
        give_children_to_init(me);
        /* **Its other threads first, and off their harts**, before the
         * address space goes. `exit_group` ends the process rather than the
         * caller, so unlike the last-thread path there may be siblings
         * still executing — and one of those on another hart would be
         * running against page tables being freed underneath it.
         *
         * If one will not leave, the address space is **leaked rather than
         * freed**: a process's worth of pages lost is a bounded cost, and
         * freeing memory another hart is still writing through is not. */
        left = end_every_sibling(me);
        if (left != 0) {
            kprintf("uspace: **%u thread(s) still on a hart; keeping the address space**\n", left);
        }
        if (!me->shares_pt && left == 0 && me->built && !no_borrower_is_left(me->pt.root)) {
            me->built = false; /* the reaping must not free them either */
        }
        if (!me->shares_pt && left == 0) {
            uspace_destroy(me);
        }
        /* **A `vfork` child that never exec'd owns no address space**: its
         * table is its parent's. Clearing `shares_pt` alone left it `built`,
         * and the parent's `wait4` then destroyed the parent's own table —
         * the frames under it too, since `free_every_frame`. A failed exec
         * (Go's child exits 253) was enough: the shell pipelines into a
         * command the board lacks froze it (2026-12-14). */
        if (me->shares_pt) {
            me->built = false;
        }
        me->shares_pt = false;
        /* **Its descriptors close now**, as on Linux, not when the slot is
         * reused: until then every pipe it held still had a writer, so a
         * parent reading its child's output through `os/exec` waited for
         * an end of file that never came. */
        fd_release_table(me);
        fd_done(); /* the last holds of its other threads, ended in their calls */
        (void)area_drop_owner(me->pid); /* after the drivers had their say */
        reclock_release_owner(me->pid); /* and the record locks with them */
        /* Whoever is waiting — a `vfork` parent, or one in `wait4`. */
        (void)sched_wake_on(me, SCHED_MAX_THREADS);
        {
            struct uproc *parent = uspace_by_pid(me->parent_pid);
            if (parent != NULL) {
                (void)sched_wake_on(parent, SCHED_MAX_THREADS);
            }
        }
    }
    sched_exit_proc(me, is_root);
}

/* Makes this hart able to run the process's threads.
 *
 * `satp` and `sstatus.SUM` are **per-hart** registers, so every hart that
 * runs a thread of this process has to set both for itself — which is the
 * least obvious consequence of going from one hart to four, and the kind of
 * thing that works on the hart that set them and faults on every other.
 *
 * SUM lets the kernel read the process's memory for a syscall's arguments.
 * Without it a supervisor load from a user page faults, which is a
 * deliberate guard against dereferencing a user pointer by accident — so it
 * is on for exactly the window where the kernel means to. */
void uspace_adopt_address_space(struct uproc *p) {
    __asm__ volatile("csrs sstatus, %0" : : "r"(SSTATUS_SUM));
    __asm__ volatile("csrw satp, %0\n\tsfence.vma zero, zero"
                     :
                     : "r"(pgtable_satp(&p->pt, 1))
                     : "memory");
}

void uspace_release_address_space(void) {
    __asm__ volatile("csrw satp, %0\n\tsfence.vma zero, zero"
                     :
                     : "r"(kernel_satp_saved)
                     : "memory");
    __asm__ volatile("csrc sstatus, %0" : : "r"(SSTATUS_SUM));
}

/* A secondary hart joining a running process. Returns when the process is
 * over. It is the whole of what a secondary does with a process: there is
 * nothing per-hart to set up beyond its own translation, because the
 * scheduler's state is shared and the kernel lock is what makes that
 * safe. */
void uspace_join(struct uproc *p) {
    uspace_adopt_address_space(p);
    sched_run();
    uspace_release_address_space();
}

/* Rounds a byte count up to whole pages, refusing a request so large that
 * rounding it would wrap. */
static bool page_count(uint64_t bytes, uint64_t *pages) {
    if (bytes == 0 || bytes > USER_TOP) {
        return false;
    }
    *pages = (bytes + PAGE_SIZE - 1u) / PAGE_SIZE;
    return true;
}

/* Backs one page of a mapping, or records a reservation by doing nothing.
 *
 * A reservation (`PROT_NONE`) deliberately leaves the range unmapped rather
 * than mapping it without permissions: an Sv39 leaf with no R, W or X is a
 * pointer to a next-level table, not a page, so "mapped but inaccessible"
 * is not something the format can express at a leaf. Leaving it absent
 * gives the same behaviour — a touch faults — without the page tables. */
/* Frames handed back to the allocator because a mapping went away. It is
 * the denominator for every theory about a write arriving through a stale
 * translation *after* the frame was reused: no frees, no such writes. */
static uint64_t freed_frames;

uint64_t uspace_freed_frames(void) {
    return freed_frames;
}

/* Frames that were not still zero after being zeroed. */
static uint32_t dirty_frames;

uint32_t uspace_dirty_frames(void) {
    return dirty_frames;
}

/* **Was the frame still zero after we zeroed it?**
 *
 * A fresh anonymous mapping must read as zero — a Go runtime relies on
 * exactly that and does not zero a span it believes came straight from the
 * kernel. The four-hart race's reproducer says it does not always hold: a
 * worker's freshly made 60,000-element slice came back with 8,648 elements
 * set, scattered from the first index to the last, which is dirty memory
 * handed out as clean.
 *
 * So the question is asked where it can still be attributed: right after
 * this page was zeroed and mapped. A frame that is already dirty here is a
 * frame somebody else is writing — one the allocator handed out twice. */
/* ── the alias audit ───────────────────────────────────────────────────── */

/* **Is any frame reachable from two addresses at once?**
 *
 * The question the whole §0 hunt comes down to. A page the kernel had just
 * zeroed and mapped was found holding a user value microseconds later, with
 * the kernel lock held and the allocator insisting the frame had been handed
 * out once — which leaves one possibility: the frame is mapped somewhere
 * else as well. Every earlier attempt at this looked in a microsecond-wide
 * window and found nothing, which says only that the window is narrow.
 *
 * So this asks the question about the **whole address space, at once**: walk
 * every leaf, count how many addresses use each frame, and report any frame
 * used twice along with the addresses. A duplicate that exists is found
 * whenever this runs, rather than when the timing happens to be right —
 * which is the difference between a measurement and a lottery ticket.
 *
 * One byte per frame of the machine, borrowed for the duration: 512 KiB for
 * QEMU's 2 GiB, 2 MiB for the board's 8 GiB. Behind `minikern.paranoid`,
 * because it is a walk of everything and a megabyte of scratch. */
struct alias_audit {
    uint8_t *seen;      /* how many addresses use each frame, saturating */
    virt_t *first;      /* where the first one was, for frames used twice */
    uint32_t frames;    /* how many frames the array covers */
    phys_t base;        /* the physical address frame 0 starts at */
    uint32_t duplicates;
    uint32_t reported;
    /* **How many user pages were examined**, because without it a clean
     * answer cannot be told from a vacuous one. If the walk yields no
     * leaves — a bug in it, a table read that fails, a process whose
     * mappings are all somewhere this does not look — the audit says "no
     * frame is mapped twice" and means nothing by it. That answer was
     * treated as proof for most of the §0 hunt. The question this file
     * keeps restating applies to instruments too: ask what it would report
     * if the thing it looks for were there, and if the answer is "the same",
     * it is not an instrument. */
    uint32_t examined;
};

static void count_one_leaf(void *ctx, virt_t va, phys_t pa, uint64_t span, uint64_t flags) {
    struct alias_audit *a = ctx;
    /* **User pages only.** The kernel's own identity map covers all of RAM
     * — every frame is "mapped" by it, and counting those would report
     * every page in the machine. A frame a *process* can reach twice is the
     * thing being looked for. */
    if ((flags & PTE_U) == 0) {
        return;
    }
    for (uint64_t off = 0; off < span; off += PAGE_SIZE) {
        phys_t frame = pa + off;
        virt_t here = va + off;
        uint64_t i = (frame - a->base) / PAGE_SIZE;
        if (frame < a->base || i >= a->frames) {
            continue;
        }
        a->examined++;
        if (a->seen[i] == 0) {
            a->seen[i] = 1;
            a->first[i] = here;
            continue;
        }
        a->duplicates++;
        if (a->reported++ < 4u) {
            kprintf("uspace: **frame %016llx is mapped twice**: %016llx and %016llx\n",
                    (unsigned long long)frame, (unsigned long long)a->first[i],
                    (unsigned long long)here);
        }
    }
}

/* Frames found reachable from two user addresses. */
static uint32_t aliased_frames;

/* What backs one address, and what else can reach that frame.
 *
 * The whole-space audit answers "is anything mapped twice"; this answers
 * "what is at *this* address, right now" — which is the question a program
 * that has just read the wrong bytes is in a position to ask, and the only
 * moment the answer is still true. It prints the entry, the region that
 * claims the address, and every other address mapping the same frame. */
void uspace_audit_address(struct uproc *p, virt_t at) {
    virt_t page = at & ~(virt_t)(PAGE_SIZE - 1u);
    phys_t phys = 0;
    uint64_t flags = 0, span = 0;
    const struct vma *r;
    virt_t others[4];
    uint32_t n;
    if (p == NULL || !p->built) {
        return;
    }
    if (!pgtable_lookup(&p->pt, page, &phys, &flags, &span)) {
        kprintf("uspace: %016llx is **not mapped at all**\n", (unsigned long long)page);
        return;
    }
    r = vma_find(&p->vmas, at);
    n = pgtable_find_mappings(&p->pt, phys, others, 4u);
    kprintf("uspace: %016llx -> frame %016llx span %llu flags %llx, region %s, %u mapping(s)\n",
            (unsigned long long)page, (unsigned long long)phys, (unsigned long long)span,
            (unsigned long long)(flags & 0x3ffu), r == NULL ? "**none**" : "ok", n);
    for (uint32_t i = 0; i < n && i < 4u; i++) {
        if (others[i] != page) {
            kprintf("uspace: **that frame is also at %016llx**\n", (unsigned long long)others[i]);
        }
    }
}

void uspace_audit_aliases(struct uproc *p) {
    struct alias_audit a = {0};
    uint32_t frames = mem_total_pages();
    if (p == NULL || !p->built || frames == 0) {
        return;
    }
    a.seen = kzalloc(frames);
    a.first = kzalloc(frames * (uint32_t)sizeof(virt_t));
    if (a.seen == NULL || a.first == NULL) {
        kfree(a.seen);
        kfree(a.first);
        kprintf("uspace: no memory for the alias audit\n");
        return;
    }
    a.frames = frames;
    a.base = mem_base_address();
    pgtable_each_leaf(&p->pt, count_one_leaf, &a);
    aliased_frames += a.duplicates;
    if (a.examined == 0) {
        kprintf("uspace: **the alias audit examined nothing** — it proves nothing\n");
    } else if (a.duplicates == 0) {
        kprintf("uspace: no frame is mapped twice, among %u user pages\n", a.examined);
    } else {
        kprintf("uspace: **%u of %u user pages share a frame**\n", a.duplicates, a.examined);
    }
    kfree(a.seen);
    kfree(a.first);
}

/* Whether the costly checks run. Off by default: reading back every page
 * the kernel zeroes is 4 KiB per fault, which is both a real cost and —
 * measured — enough of a change in timing to hide the race it is looking
 * for. `minikern.paranoid` turns it on for a hunt. */
static bool paranoid;

void uspace_set_paranoid(bool on) {
    paranoid = on;
}

/* **Only meaningful on one hart**, and the reason is worth stating where it
 * is defined rather than discovered twice.
 *
 * This runs after `pgtable_map`, with the kernel lock held — which keeps
 * other harts out of the *kernel* and not out of the page. A thread of the
 * same process in user mode on another hart can touch the address the
 * instant it becomes mapped, because a TLB miss is resolved by the hardware
 * walking the tables and needs no kernel at all. So on four harts a
 * non-zero reading here means "the program got there first", which is
 * legitimate and is indistinguishable from the corruption this was built to
 * catch. It reported exactly that once, and the §0 hunt chased it for a
 * long time. */
static void check_the_frame_is_clean(phys_t page, virt_t va) {
    const volatile uint64_t *words = (const volatile uint64_t *)frame_at(page);
    if (!paranoid) {
        return;
    }
    /* **And that the mapping leads to this frame.**
     *
     * The frame is verified zero through the *identity* map — the physical
     * address — and the program reads it through its own virtual one. Those
     * are the same memory only if the entry that was just written says so,
     * and the corruption being chased is a program reading something other
     * than the page it was given. Walking the table back is the one way to
     * ask whether the two addresses agree. */
    {
        struct uproc *me = uspace_current();
        phys_t got = 0;
        uint64_t flags = 0, span = 0;
        if (me != NULL && (!pgtable_lookup(&me->pt, va, &got, &flags, &span) ||
                           (got & ~(phys_t)(PAGE_SIZE - 1u)) != page)) {
            if (dirty_frames++ == 0) {
                kprintf("\nuspace: **%016llx does not lead to the frame it was given**:"
                        " mapped %016llx, found %016llx\n",
                        (unsigned long long)va, (unsigned long long)page,
                        (unsigned long long)got);
            }
            return;
        }
    }
    for (uint32_t i = 0; i < PAGE_SIZE / 8u; i++) {
        if (words[i] == 0) {
            continue;
        }
        if (dirty_frames++ == 0) {
            virt_t where[4] = {0};
            struct uproc *me = uspace_current();
            uint32_t n = me == NULL ? 0u : pgtable_find_mappings(&me->pt, page, where, 4u);
            kprintf("\nuspace: **the frame just zeroed for %016llx is not zero**:"
                    " word %u of %016llx is %016llx\n",
                    (unsigned long long)va, i, (unsigned long long)page,
                    (unsigned long long)words[i]);
            kprintf("uspace:   %u addresses map that frame: %016llx %016llx %016llx %016llx\n", n,
                    (unsigned long long)where[0], (unsigned long long)where[1],
                    (unsigned long long)where[2], (unsigned long long)where[3]);
        }
        return;
    }
}

/* Pages two harts both decided to back. Each one is a frame that was live
 * in somebody's TLB while the page table pointed somewhere else. */
static uint32_t backed_twice;

uint32_t uspace_backed_twice(void) {
    return backed_twice;
}

/* Pages reclaimed because free memory had fallen below the watermark,
 * rather than because a program asked. */
static uint64_t pages_out_unasked;

uint64_t uspace_pages_out_unasked(void) {
    return pages_out_unasked;
}

/* Pages out, if free memory is below the watermark.
 *
 * **Here, at the moment a page is needed**, rather than on a timer: this is
 * the one place that knows memory is about to be consumed, and a reclaim
 * that runs just before an allocation is a reclaim whose result is still
 * true when the allocation happens. A housekeeping beat would be the other
 * option and would have to guess how much to free.
 *
 * It reclaims from **this** process, which is the honest limit of what this
 * knows: there is no global page list, so "the coldest page on the machine"
 * is not a question anything here can answer. The process that is
 * allocating is at least a process whose pages exist, and under real
 * pressure every process reaches this path.
 *
 * A failure to reclaim is not an error. The allocation below may still
 * succeed — the watermark is where reclaim *starts*, not where memory runs
 * out — and if it does not, the caller gets `KERR_NOMEM` from the
 * allocator, which is the truthful answer. */
static void reclaim_if_short(struct uproc *p) {
    uint32_t mark = swap_watermark();
    uint32_t free_now;
    uint32_t want;
    if (mark == 0 || !swap_enabled()) {
        return;
    }
    free_now = mem_free_pages_count();
    if (free_now >= mark) {
        return;
    }
    /* **Only as many as the watermark is short of**, and never more than a
     * batch.
     *
     * The first version asked for a fixed batch whenever it was below the
     * mark, which is a thrash loop by construction: every fault paged out
     * thirty-two pages, the program faulted them back in, and each of
     * *those* faults paged out thirty-two more. The program made progress
     * only in the sense that a treadmill does, and on the board it looked
     * like a hang — a boot that stops with no output, because the program
     * never reached its exit.
     *
     * Asking for the deficit makes the policy self-limiting: paging out a
     * page frees a frame, so the deficit falls as it is served and the
     * sweep stops of its own accord. That is what a watermark means — the
     * point at which reclaim starts, not an amount to reclaim. */
    want = mark - free_now;
    want = want < SWAP_RECLAIM_BATCH ? want : SWAP_RECLAIM_BATCH;
    {
        uint32_t got;
        got = uspace_reclaim_pages(p, want);
        pages_out_unasked += got;
        if (fault_trace > 0) {
            kprintf("swap: reclaim %u of %u (free %u, mark %u)\n", got, want, free_now,
                    mark);
        }
    }
}

static int back_one_page(struct uproc *p, virt_t va, uint32_t prot) {
    phys_t page = 0;
    phys_t already = 0;
    uint64_t flags = 0, span = 0;
    int rc;
    if (prot == 0) {
        return KERR_OK;
    }
    /* **Already backed, so back nothing.**
     *
     * Every caller decided to back this address by finding it absent, and
     * that decision is a test followed by an act. If the two are not one
     * step, two harts can both find the page absent and both back it: each
     * allocates a frame, each maps it, and the second entry replaces the
     * first. The process is left with the *second* frame, and the first one
     * is still live in any hart whose TLB cached the first translation —
     * so two harts write to two different copies of one page, each losing
     * the other's stores, until something flushes.
     *
     * Nothing already built could see it. One address holds one entry, so
     * an alias audit finds nothing; the two frames are different, so the
     * allocator's double-hand-out check finds nothing; and never reusing a
     * frame does not help, because both frames are genuinely new.
     *
     * So the check lives **here**, where the act is, rather than being
     * repeated at each caller — and the answer is `KERR_OK` because the
     * caller's goal is that the page be present, which it is — so this is
     * `KERR_EXIST` rather than `KERR_OK`, and every caller reads it as
     * success. The distinction is not pedantry: a file-backed region fills
     * the page from its file *after* backing it, and "already there" must
     * not be followed by reading the file over whatever is in it. */
    if (pgtable_lookup(&p->pt, va, &already, &flags, &span)) {
        backed_twice++;
        return KERR_EXIST;
    }
    rc = mem_alloc_user_pages(1, 1, &page);
    if (rc != KERR_OK) {
        return rc;
    }
    zero_frames(page, PAGE_SIZE);
    rc = pgtable_map(&p->pt, va, page, PAGE_SIZE, prot_bits(prot));
    if (rc != KERR_OK) {
        mem_free_pages(page, 1);
        return rc;
    }
    check_the_frame_is_clean(page, va);
    return rc;
}

/* How many 4 KiB frames a 2 MiB page is made of. */
#define MEGAPAGE_PAGES ((uint32_t)(MEGAPAGE_SIZE / PAGE_SIZE))

/* Megapages handed to user space, and the frames they cost. */
static uint64_t huge_pages;

uint64_t uspace_huge_pages(void) {
    return huge_pages;
}

/* Backs one 2 MiB block as a **single** leaf entry.
 *
 * The whole point is the one entry: 512 frames reached through one
 * translation, so a program walking that memory takes one TLB entry where
 * it would have taken 512. Sv39 says nothing special about it — a leaf at
 * level 1 *is* a 2 MiB page — but it does demand that both the virtual and
 * the physical address be 2 MiB aligned, which is why the frames are asked
 * for with that alignment and the placement had to learn about it too.
 *
 * It is a contiguous physical allocation, which is a thing that gets harder
 * as memory fragments: the caller falls back to 4 KiB pages rather than
 * failing, because a mapping that works slowly is worth more than one that
 * does not exist. */
/* **2 MiB blocks zeroed ahead, by idle harts, with the lock released.**
 *
 * Zeroing a block takes ~2.5 ms of DRAM bandwidth, and done in the fault
 * that needs it, that is 2.5 ms of kernel lock — the longest hold in a Go
 * run once the console was queued. An idle hart claims one block under the
 * lock, zeroes it a `ZERO_STEP` at a time *without* the lock (nothing else
 * knows the block exists), and files it here; a fault takes a filed block
 * when there is one and zeroes inline when there is not. A step, not the
 * whole block, so a hart that is zeroing answers new work within ~0.3 ms.
 * `minikern.nozeroahead` is the control. */
static bool transparent_on; /* defined with the other huge-page state, below */
#define ZEROED_POOL 4u
#define ZERO_STEP (256u * 1024u)
static phys_t zeroed_pool[ZEROED_POOL];
static uint32_t zeroed_count;
static phys_t zeroing_block;  /* being zeroed; 0 when none */
static uint64_t zeroing_done; /* bytes of it already zero */
static bool zeroing_claimed;  /* a hart is zeroing it now, unlocked */
static bool zero_ahead_on = true;
static uint64_t zeroed_taken, zeroed_inline;

void uspace_set_zero_ahead(bool on) {
    zero_ahead_on = on;
}

void uspace_zeroed_blocks(uint64_t *taken, uint64_t *inline_zeroed) {
    *taken = zeroed_taken;
    *inline_zeroed = zeroed_inline;
}

/* Claims a block to zero, allocating one when none is in progress. */
static bool claim_a_block_to_zero(void) {
    if (!zero_ahead_on || !transparent_on || zeroing_claimed || zeroed_count == ZEROED_POOL) {
        return false;
    }
    if (zeroing_block == 0 &&
        mem_alloc_user_pages(MEGAPAGE_PAGES, MEGAPAGE_PAGES, &zeroing_block) != KERR_OK) {
        zeroing_block = 0;
        return false;
    }
    zeroing_claimed = true;
    return true;
}

/* Whether the next step's range lies inside the frames the allocator owns.
 * A block or offset outside it is a corrupted record — once a 152 GiB address
 * that faulted the zeroing hart with the kernel lock about to be wanted back,
 * which froze the board. Said once, with the whole record, and the block is
 * dropped rather than zeroed. */
static bool zeroing_step_is_ram(void) {
    phys_t lo = mem_base_address();
    phys_t hi = lo + (phys_t)mem_total_pages() * PAGE_SIZE;
    phys_t at = zeroing_block + zeroing_done;
    static bool said;
    if (zeroing_block >= lo && zeroing_done < MEGAPAGE_SIZE && at + ZERO_STEP <= hi &&
        !mem_range_is_kept(at, ZERO_STEP)) {
        return true;
    }
    if (!said) {
        said = true;
        kprintf("uspace: ZERO-AHEAD RECORD CORRUPT: block %llx done %llx count %u ram %llx-%llx\n",
                (unsigned long long)zeroing_block, (unsigned long long)zeroing_done,
                (unsigned)zeroed_count, (unsigned long long)lo, (unsigned long long)hi);
    }
    zeroing_block = 0;
    zeroing_done = 0;
    return false;
}

bool uspace_zero_ahead(void) {
    phys_t at;
    if (!claim_a_block_to_zero()) {
        return false;
    }
    if (!zeroing_step_is_ram()) {
        zeroing_claimed = false;
        return false;
    }
    at = zeroing_block + zeroing_done;
    klock_exit(true);
    zero_frames(at, ZERO_STEP);
    (void)klock_enter();
    zeroing_claimed = false;
    zeroing_done += ZERO_STEP;
    if (zeroing_done == MEGAPAGE_SIZE) {
        zeroed_pool[zeroed_count++] = zeroing_block;
        zeroing_block = 0;
        zeroing_done = 0;
    }
    return true;
}

/* **Filled once at boot**, before the first program: idle harts only reach
 * the scheduler's idle loop when a program starts, and a Go start faults its
 * first 2 MiB pages within milliseconds — a pool of 2, 4 or 8 filled only by
 * idle harts still had one fault zero inline every run. ~10 ms of boot. */
void uspace_fill_zeroed_pool(void) {
    phys_t block = 0;
    while (zero_ahead_on && transparent_on && zeroed_count < ZEROED_POOL &&
           mem_alloc_pages(MEGAPAGE_PAGES, MEGAPAGE_PAGES, &block) == KERR_OK) {
        zero_frames(block, MEGAPAGE_SIZE);
        zeroed_pool[zeroed_count++] = block;
    }
}

/* A zeroed 2 MiB block: a filed one, or one allocated and zeroed now. */
static int zeroed_megapage(phys_t *block) {
    int rc;
    if (zeroed_count != 0u) {
        *block = zeroed_pool[--zeroed_count];
        zeroed_taken++;
        return KERR_OK;
    }
    rc = mem_alloc_user_pages(MEGAPAGE_PAGES, MEGAPAGE_PAGES, block);
    if (rc == KERR_OK) {
        zero_frames(*block, MEGAPAGE_SIZE);
        zeroed_inline++;
    }
    return rc;
}

static int back_one_megapage(struct uproc *p, virt_t base, uint32_t prot) {
    phys_t block = 0;
    int rc = zeroed_megapage(&block);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = pgtable_map(&p->pt, base, block, MEGAPAGE_SIZE, prot_bits(prot));
    if (rc != KERR_OK) {
        mem_free_pages(block, MEGAPAGE_PAGES);
        return rc;
    }
    huge_pages++;
    return KERR_OK;
}

static void published_removal(const struct uproc *p);

/* Megapages split into 4 KiB pages, and transparent ones made. */
static uint64_t split_megapages;
static uint64_t transparent_pages;
static bool transparent_on = true;

void uspace_set_transparent_huge(bool on) {
    transparent_on = on;
}

uint64_t uspace_split_megapages(void) {
    return split_megapages;
}

uint64_t uspace_transparent_pages(void) {
    return transparent_pages;
}

bool uspace_transparent_huge_on(void) {
    return transparent_on;
}

/* Turns the 2 MiB leaf covering `va`, if there is one, into 512 4 KiB
 * leaves over **the same frames with the same rights** — so no byte a
 * program can read changes, and every page-by-page operation (discard,
 * unmap, protect, move, swap, fork) is correct on what follows. The frames
 * can be freed one at a time afterwards: the allocator keeps no block size.
 *
 * Only the level-0 table can run out; then the megapage is put back as it
 * was and the caller is refused. */
static int split_huge(struct uproc *p, virt_t va) {
    virt_t base = va & ~(virt_t)(MEGAPAGE_SIZE - 1u);
    phys_t phys = 0;
    uint64_t flags = 0, size = 0;
    int rc = KERR_OK;
    if (!pgtable_lookup(&p->pt, va, &phys, &flags, &size) || size != MEGAPAGE_SIZE) {
        return KERR_OK;
    }
    phys &= ~(phys_t)(MEGAPAGE_SIZE - 1u);
    (void)pgtable_unmap(&p->pt, base);
    published_removal(p);
    for (uint32_t i = 0; rc == KERR_OK && i < MEGAPAGE_PAGES; i++) {
        rc = pgtable_map(&p->pt, base + i * PAGE_SIZE, phys + i * PAGE_SIZE, PAGE_SIZE, flags);
    }
    if (rc != KERR_OK) {
        for (uint32_t i = 0; i < MEGAPAGE_PAGES; i++) {
            (void)pgtable_unmap(&p->pt, base + i * PAGE_SIZE);
        }
        published_removal(p);
        (void)pgtable_map(&p->pt, base, phys, MEGAPAGE_SIZE, flags);
        return rc;
    }
    split_megapages++;
    return KERR_OK;
}

/* Splits the megapages that [at, end) covers only in part, so an operation
 * on the range cannot reach past either end of it. */
static int split_huge_edges(struct uproc *p, virt_t at, virt_t end) {
    int rc = (at & (MEGAPAGE_SIZE - 1u)) != 0 ? split_huge(p, at) : KERR_OK;
    if (rc == KERR_OK && end > at && (end & (MEGAPAGE_SIZE - 1u)) != 0) {
        rc = split_huge(p, end - 1u);
    }
    return rc;
}

/* Splits every megapage in [at, end). */
static int split_huge_in(struct uproc *p, virt_t at, virt_t end) {
    int rc = KERR_OK;
    for (virt_t va = at & ~(virt_t)(MEGAPAGE_SIZE - 1u); rc == KERR_OK && va < end;
         va += MEGAPAGE_SIZE) {
        rc = split_huge(p, va > at ? va : at);
    }
    return rc;
}

/* Whether the 2 MiB window around `va` may get a transparent megapage: an
 * anonymous, private region that is not the growing stack covers all of
 * it. A window with any page already in it is refused by `pgtable_map`
 * (its level-0 table exists), so 4 KiB pages are never replaced. */
static bool transparent_window(const struct vma *r, virt_t base) {
    return transparent_on && r->file == NULL && r->prot != 0 &&
           (r->flags & (VMA_HUGE | VMA_GROWSDOWN)) == 0 && base >= r->start &&
           r->end - base >= MEGAPAGE_SIZE;
}

/* How many pages have been filled from a file at their first touch. */
static uint64_t file_pages;

/* Whether a file's cached frames are mapped as they are (`minikern.nosharepages`
 * is the control: every page a copy, as before K5.2). */
void uspace_share_file_pages(bool on) {
    share_file_pages = on;
}

uint64_t uspace_file_pages(void) {
    return file_pages;
}

/* A file's page, backed: **filled before any thread can reach it.**
 *
 * The page was mapped zeroed and filled after, and a process's other
 * threads run on other harts with no lock to stop them: one that came to
 * the page in between ran or read zeroes. As code that is an illegal
 * instruction where memory, looked at afterwards, holds a sound one; as data
 * it is silent. Fetching the file's bytes can also wait for the disk, which
 * made the window as long as a read of the whole file. Firefox, with its
 * dozens of threads faulting one library in, died of it one start in a few
 * (2026-12-24).
 *
 * So the order is: the file's bytes (which may sleep, and after which the
 * page may be somebody else's: looked up only then), a frame of their own,
 * filled; the harts' instruction caches told, for a page that may be run
 * (they may remember the frame's last tenant); and only then the mapping.
 *
 * A file mapped past its end still gets a page: the rest is zero, as Linux
 * has it. It reads through the kernel's own copy of the file rather than
 * the disk, because that is what `openat` produced (`fdobjects.c`). */
/* Pages of files mapped as the cache's own frames, not copied. */
static uint64_t file_pages_shared;

uint64_t uspace_file_pages_shared(void) {
    return file_pages_shared;
}

/* The cache's frame of a file's page, mapped as one more user of it
 * (plan K5.2): no frame of the process's own, and no copy. **Never
 * writable**: a region that may be written gets the page copy-on-write,
 * and the store that comes copies it (`uspace_break_cow`), as after a
 * fork; so nothing a program does reaches the cache's bytes or another
 * program's view of the file. The frame holds the file's page whole, the
 * rest of a last page zero, and the harts were told of it when it was read
 * (`kernel/filecache.c`). */
static int map_cache_frame(struct uproc *p, const struct vma *r, virt_t page, const uint8_t *from) {
    phys_t frame = filecache_frame(from);
    uint64_t bits = prot_bits(r->prot);
    int rc = frame != 0 ? mem_share_page(frame) : KERR_FAULT;
    if (rc != KERR_OK) {
        return rc;
    }
    bits = (bits & PTE_W) != 0 ? (bits & ~(uint64_t)PTE_W) | PTE_COW : bits;
    rc = pgtable_map(&p->pt, page, frame, PAGE_SIZE, bits);
    if (rc != KERR_OK) {
        (void)mem_free_pages(frame, 1);
        return rc;
    }
    file_pages_shared++;
    return KERR_OK;
}

static int back_file_page(struct uproc *p, const struct vma *r, virt_t page) {
    const uint8_t *bytes = NULL;
    uint32_t size = 0;
    uint64_t at = r->offset + (page - r->start), flags = 0, span = 0;
    phys_t frame = 0, already = 0;
    bool frames = false;
    bool known = fdobjects_file_of_object(r->file, &bytes, &size, &frames) == KERR_OK;
    int rc;
    if (r->prot == 0) {
        return KERR_OK;
    }
    if (pgtable_lookup(&p->pt, page, &already, &flags, &span)) {
        backed_twice++;
        return KERR_EXIST;
    }
    if (known && frames && share_file_pages && at < size && (at & (PAGE_SIZE - 1u)) == 0) {
        return map_cache_frame(p, r, page, bytes + at);
    }
    rc = mem_alloc_user_pages(1, 1, &frame);
    if (rc != KERR_OK) {
        return rc;
    }
    zero_frames(frame, PAGE_SIZE);
    if (known && at < size) {
        copy_to_frames(frame, bytes + at, size - at < PAGE_SIZE ? size - at : PAGE_SIZE);
    }
    if ((r->prot & PROT_EXEC) != 0) {
        mmu_sync_code_everywhere();
    }
    rc = pgtable_map(&p->pt, page, frame, PAGE_SIZE, prot_bits(r->prot));
    if (rc != KERR_OK) {
        mem_free_pages(frame, 1);
        return rc;
    }
    file_pages++;
    return KERR_OK;
}

/* Huge pages filled from a file. */
static uint64_t file_megapages;

uint64_t uspace_file_megapages(void) {
    return file_megapages;
}

/* A 2 MiB page for a file mapping's window, filled from the file.
 *
 * Only where it is the same memory a page at a time would have been: the
 * window lies inside the region, its offset in the file is 2 MiB aligned
 * (the address is, so the two line up), and **the whole window is file
 * data** — a window running past the end would need its tail zeroed and
 * buys little. Every file mapping is private here (`MAP_SHARED` is
 * refused), so the page is the process's own copy, as each small one is. */
/* A 2 MiB page filled with `from` and only then mapped, the harts'
 * instruction caches told first when it may be run: as back_file_page, and
 * for its reason. */
static int map_filled_megapage(struct uproc *p, virt_t base, uint32_t prot, const uint8_t *from) {
    phys_t block = 0;
    int rc = zeroed_megapage(&block);
    if (rc != KERR_OK) {
        return rc;
    }
    copy_to_frames(block, from, MEGAPAGE_SIZE);
    if ((prot & PROT_EXEC) != 0) {
        mmu_sync_code_everywhere();
    }
    rc = pgtable_map(&p->pt, base, block, MEGAPAGE_SIZE, prot_bits(prot));
    if (rc != KERR_OK) {
        mem_free_pages(block, MEGAPAGE_PAGES);
        return rc;
    }
    huge_pages++;
    file_megapages++;
    return KERR_OK;
}

static int back_file_megapage(struct uproc *p, const struct vma *r, virt_t base) {
    const uint8_t *bytes = NULL;
    uint32_t size = 0;
    uint64_t at = r->offset + (base - r->start);
    /* The file's bytes first: fetching them may sleep, and what is asked of
     * the page table after must be asked of it as it then is. */
    bool frames = false;
    bool known = fdobjects_file_of_object(r->file, &bytes, &size, &frames) == KERR_OK;
    /* A file whose frames can be shared is mapped a page at a time: a 2 MiB
     * page here is a copy of its own for each process, which is what sharing
     * is for avoiding. */
    if (!known || (frames && share_file_pages) || !transparent_on || r->prot == 0 || base < r->start || r->end - base < MEGAPAGE_SIZE ||
        (at & (MEGAPAGE_SIZE - 1u)) != 0 || !pgtable_megapage_free(&p->pt, base) || at + MEGAPAGE_SIZE > size) {
        return KERR_NOTSUP;
    }
    return map_filled_megapage(p, base, r->prot, bytes + at);
}

/* Pages of a shared device mapping put into an address space, by a fault,
 * by `MAP_POPULATE` or by `fork`. */
static uint64_t shared_pages;

uint64_t uspace_shared_pages(void) {
    return shared_pages;
}

/* Maps the device's own frame at `va` of a `MAP_SHARED` region.
 *
 * **No frame is allocated and nothing is zeroed or filled**: the frame is
 * the device's, and what is in it is the device's contents — a framebuffer
 * another process drew in. The mapping takes a share (`mem_share_page`), so
 * `munmap`, exit and `MADV_DONTNEED` give back the share and never the
 * frame, which the device keeps holding. `KERR_EXIST` as `back_one_page`
 * answers it, for the same race. */
static int back_shared_page(struct uproc *p, const struct vma *r, virt_t va) {
    struct file *f = r->file;
    phys_t phys = 0, already = 0;
    uint64_t flags = 0, span = 0;
    int rc;
    if (r->prot == 0) {
        return KERR_OK;
    }
    if (pgtable_lookup(&p->pt, va, &already, &flags, &span)) {
        backed_twice++;
        return KERR_EXIST;
    }
    rc = f->ops->map_page(f, r->offset + (va - r->start), &phys);
    rc = rc != KERR_OK ? rc : mem_share_page(phys);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = pgtable_map(&p->pt, va, phys, PAGE_SIZE, prot_bits(r->prot));
    if (rc != KERR_OK) {
        (void)mem_free_pages(phys, 1); /* the share, not the frame */
        return rc;
    }
    shared_pages++;
    return KERR_OK;
}

/* Whether a page of a private file mapping lies wholly past the file's end,
 * where Linux answers a touch with `SIGBUS`: zeroes there would be invented
 * file contents. */
static bool past_the_file(const struct vma *r, virt_t page) {
    const uint8_t *bytes = NULL;
    uint32_t size = 0;
    bool frames = false;
    return r->file != NULL && (r->flags & VMA_SHARED) == 0 &&
           fdobjects_file_of_object(r->file, &bytes, &size, &frames) == KERR_OK &&
           r->offset + (page - r->start) >= size;
}

/* Backs whatever the region says belongs at `va`: a 2 MiB block for a
 * region that asked for huge pages and has room for a whole one, a 4 KiB
 * page otherwise.
 *
 * Both conditions matter. A region's *edges* are not necessarily 2 MiB
 * aligned even when its interior is, and a megapage mapped past the end of
 * its region would give the program memory it never asked for — reachable,
 * and in the way of the next mapping. */
static int back_for_region(struct uproc *p, const struct vma *r, virt_t va) {
    virt_t base = va & ~(virt_t)(MEGAPAGE_SIZE - 1u);
    virt_t page = va & ~(virt_t)(PAGE_SIZE - 1u);
    uint64_t caller = klock_tag_now();
    int rc = back_for_region_traced(p, r, base, page);
    klock_tag(caller);
    return rc;
}

/* `back_for_region`, its steps tagged (0x40 shared, 0x41 huge, 0x42 THP, 0x43 file, 0x44 one page). */
static int back_for_region_traced(struct uproc *p, const struct vma *r, virt_t base, virt_t page) {
    int rc;
    klock_tag(KLOCK_TAG_STEP + 0x40u);
    if ((r->flags & VMA_SHARED) != 0) {
        rc = back_shared_page(p, r, page);
        return rc == KERR_EXIST ? KERR_OK : rc;
    }
    klock_tag(KLOCK_TAG_STEP + 0x41u);
    if (r->file == NULL && (r->flags & VMA_HUGE) != 0 && base >= r->start &&
        r->end - base >= MEGAPAGE_SIZE && pgtable_megapage_free(&p->pt, base) &&
        back_one_megapage(p, base, r->prot) == KERR_OK) {
        return KERR_OK;
    }
    /* **Transparent huge pages**: the same 2 MiB page, unasked, wherever an
     * ordinary anonymous region covers a whole aligned window that nothing
     * has touched yet — Linux's `always`. One TLB entry where there would
     * be 512, for a Go heap that never says `MAP_HUGETLB`. Everything that
     * works page by page splits it first (`split_huge`). */
    klock_tag(KLOCK_TAG_STEP + 0x42u);
    if (transparent_window(r, base) && pgtable_megapage_free(&p->pt, base) &&
        back_one_megapage(p, base, r->prot) == KERR_OK) {
        transparent_pages++;
        return KERR_OK;
    }
    klock_tag(KLOCK_TAG_STEP + 0x43u);
    if (r->file != NULL && back_file_megapage(p, r, base) == KERR_OK) {
        return KERR_OK;
    }
    klock_tag(KLOCK_TAG_STEP + 0x44u);
    if (past_the_file(r, page)) {
        return KERR_FAULT; /* there is no such part of the file: `SIGBUS` */
    }
    rc = r->file != NULL ? back_file_page(p, r, page) : back_one_page(p, page, r->prot);
    return rc == KERR_EXIST ? KERR_OK : rc; /* somebody else backed it; its contents are theirs */
}

/* ── a lock for each address space (plan K4.3, step 4b) ──────────────────
 *
 * **What it is.** A spinning lock for each page table, found by the table's
 * root (so a `vfork` child, which runs on its parent's table, has its
 * parent's). Two rules make it:
 *
 *   1. Whoever holds the kernel lock holds the lock of the process it runs
 *      as, from the moment it has the kernel lock to the moment it gives it
 *      (`klock_set_companion`: every take and give there is).
 *   2. The one path that takes this lock alone is `uspace_fault_without_the_lock`.
 *
 * So everything the kernel lock's holders do to a process's regions and
 * table is kept apart from that path with no change to any of them. What
 * rule 1 rests on: a process's regions and table are changed only by its
 * own threads (`mmap`, `munmap`, `mprotect`, a fault, `fork` reading the
 * parent's, `execve`, exit) or when it has no thread left to fault (a
 * reaper freeing a zombie). A new path that changes ANOTHER live process's
 * regions or table must take that process's lock itself.
 *
 * **What the short path serves**: a load or a store on a page that is not
 * there, in an ordinary private region with no file behind it, with the
 * right to do what was tried, where no 2 MiB page would be given, with
 * memory not short and no swap. Three quarters of a browser's fault time
 * (docs/kernel/locking.md, stage 4). Everything else is declined and goes
 * the long way, as before.
 *
 * In the order of locks: kernel lock, then this, then the allocator's.
 * `minikern.spacelock` switches it on; off, no lock is taken anywhere. */
#define SPACE_LOCKS 64u

static struct spinlock space_locks[SPACE_LOCKS];
static struct spinlock *space_lock_held[SMP_MAX_HARTS]; /* the one this hart took with the kernel lock */
static bool space_locks_on;
static uint64_t fresh_without_the_lock, fresh_declined;

static struct spinlock *space_lock_of(const struct uproc *p) {
    return &space_locks[((uintptr_t)p->pt.root >> 12) % SPACE_LOCKS];
}

/* With the kernel lock just taken: the lock of the process this hart runs as, when it runs as one. */
static void take_the_space_lock(void) {
    const struct uproc *me = sched_current_proc();
    uint32_t h = smp_hart_index();
    if (!space_locks_on || me == NULL || me->pt.root == NULL || h >= SMP_MAX_HARTS) {
        return;
    }
    space_lock_held[h] = space_lock_of(me);
    spin_lock(space_lock_held[h]);
}

/* With the kernel lock about to be given: the lock taken with it, if one was. */
static void give_the_space_lock(void) {
    uint32_t h = smp_hart_index();
    if (h < SMP_MAX_HARTS && space_lock_held[h] != NULL) {
        spin_unlock(space_lock_held[h]);
        space_lock_held[h] = NULL;
    }
}

/* Why a fault was not served under the process's own lock, loosely counted (`/proc/allocator`): no region, a
 * file's, a shared one, an executable one, other rights or a huge one, a 2 MiB window, a page already mapped
 * (a copy on write, a stale translation), no frame to spare, a table shared with another process, the rest. */
static uint64_t declined_why[10];

void uspace_declined_faults(uint64_t out[10]) {
    for (uint32_t k = 0; k < 10u; k++) {
        out[k] = declined_why[k];
    }
}

/* The region a simple fault at `at` may be served in, for an access that needs `want`; NULL for any other. */
static const struct vma *plain_region_at(const struct uproc *me, virt_t at, uint32_t want) {
    const struct vma *r = vma_find(&me->vmas, at);
    virt_t base = at & ~(virt_t)(MEGAPAGE_SIZE - 1u);
    if (r == NULL || r->file != NULL || (r->prot & want) == 0 || (r->prot & PROT_EXEC) != 0 ||
        (r->flags & (VMA_SHARED | VMA_HUGE)) != 0) {
        declined_why[r == NULL ? 0 : r->file != NULL ? 1 : (r->flags & VMA_SHARED) != 0 ? 2 : (r->prot & PROT_EXEC) != 0 ? 3 : 4]++;
        return NULL;
    }
    if (transparent_window(r, base) && pgtable_megapage_free(&me->pt, base)) {
        declined_why[5]++;
        return NULL; /* a 2 MiB page would be given: the long way knows how */
    }
    return r;
}

/* A fresh page for `page` of the process, under its lock alone: true when it is there now. */
static bool back_a_fresh_page(struct uproc *me, virt_t page, uint32_t prot) {
    phys_t frame = 0, there = 0;
    uint64_t flags = 0, span = 0;
    uint32_t slot = 0;
    if (pgtable_lookup(&me->pt, page, &there, &flags, &span) || pgtable_swapped_slot(&me->pt, page, &slot)) {
        declined_why[6]++;
        return false; /* mapped (a copy-on-write store, a stale translation) or out in swap: the long way */
    }
    if (mem_alloc_user_page_when_plenty(&frame) != KERR_OK) {
        declined_why[7]++;
        return false;
    }
    zero_frames(frame, PAGE_SIZE);
    if (pgtable_map(&me->pt, page, frame, PAGE_SIZE, prot_bits(prot)) != KERR_OK) {
        mem_free_pages(frame, 1);
        return false;
    }
    mmu_flush_tlb_local_page(page);
    return true;
}

/* **A file's page under the process's lock alone** (the Firefox investigation, 2027-01-01: one start of a
 * browser took the kernel lock 75,000 times for these). The ordinary answer (`back_file_page`,
 * `map_cache_frame`) is the cache's own frame mapped as one more user of it, never writable, and each of its
 * steps is safe here: the region holds the file, so its bytes stay; the frame behind a byte is asked with the
 * table's change count read before and after (`filecache_frame_steady`); a share of a frame is the
 * allocator's own lock; the table entry is this process's. Everything else goes the long way, as before: a
 * shared or huge region, a window a 2 MiB file page could take, a page past the file's end or already there,
 * bytes that are not the cache's frames. `minikern.nofilefaults` is the control. */
static bool file_faults_free = true;
static uint64_t file_pages_without_the_lock;

void uspace_file_faults_without_the_lock(bool on) {
    file_faults_free = on;
}

uint64_t uspace_file_pages_without_the_lock(void) {
    return __atomic_load_n(&file_pages_without_the_lock, __ATOMIC_RELAXED);
}

static const struct vma *file_region_at(const struct uproc *me, virt_t at, uint32_t want) {
    const struct vma *r = vma_find(&me->vmas, at);
    virt_t base = at & ~(virt_t)(MEGAPAGE_SIZE - 1u);
    if (!file_faults_free || r == NULL || r->file == NULL || (r->prot & want) == 0 ||
        (r->flags & (VMA_SHARED | VMA_HUGE)) != 0) {
        return NULL;
    }
    if (base >= r->start && r->end - base >= MEGAPAGE_SIZE && pgtable_megapage_free(&me->pt, base)) {
        return NULL; /* a 2 MiB page of the file may be given: the long way decides */
    }
    return r;
}

static bool back_a_file_page(struct uproc *me, const struct vma *r, virt_t page) {
    const uint8_t *bytes = NULL;
    uint32_t size = 0, slot = 0;
    uint64_t at = r->offset + (page - r->start), flags = 0, span = 0, bits = prot_bits(r->prot);
    phys_t frame = 0, there = 0;
    bool frames = false;
    if (fdobjects_file_of_object(r->file, &bytes, &size, &frames) != KERR_OK || !frames || !share_file_pages ||
        at >= size || (at & (PAGE_SIZE - 1u)) != 0 || pgtable_lookup(&me->pt, page, &there, &flags, &span) ||
        pgtable_swapped_slot(&me->pt, page, &slot) || !filecache_frame_steady(bytes + at, &frame)) {
        return false;
    }
    if (mem_share_page(frame) != KERR_OK) {
        return false;
    }
    bits = (bits & PTE_W) != 0 ? (bits & ~(uint64_t)PTE_W) | PTE_COW : bits;
    if (pgtable_map(&me->pt, page, frame, PAGE_SIZE, bits) != KERR_OK) {
        (void)mem_free_pages(frame, 1);
        return false;
    }
    mmu_flush_tlb_local_page(page);
    __atomic_add_fetch(&file_pages_without_the_lock, 1u, __ATOMIC_RELAXED);
    return true;
}

/* **`fcntl(fd, F_GETFD)` and `F_SETFD` under the process's own lock alone** (2027-01-02). musl's `open`
 * with O_CLOEXEC is `openat` and then `fcntl(F_SETFD)`: a whole trip through the kernel lock to set one bit
 * of the caller's own descriptor table, a third of what an open-and-close costs here. The table and its
 * close-on-exec bits are the process's; every other thread of it that is in the kernel holds this lock with
 * the kernel lock, and nobody else writes them. Everything else `fcntl` does goes the usual way, and so does
 * a process that borrows its tables (a vfork child) or has none of its own locks. */
#define FCNTL_GETFD 1u
#define FCNTL_SETFD 2u

bool uspace_fcntl_without_the_lock(struct trapframe *tf) {
    struct uproc *me = sched_current_proc();
    uint64_t fd = tf->x[10], cmd = tf->x[11];
    struct spinlock *lock;
    bool there;
    if ((cmd != FCNTL_GETFD && cmd != FCNTL_SETFD) || fd >= FD_MAX || !space_locks_on || me == NULL ||
        me->pt.root == NULL || me->shares_pt) {
        return false;
    }
    lock = space_lock_of(me);
    spin_lock(lock);
    there = me->fds[fd] != NULL;
    if (there && cmd == FCNTL_SETFD) {
        uint64_t bit = (uint64_t)1 << (fd % 64u);
        me->fd_cloexec[fd / 64u] = (tf->x[12] & 1u) != 0 ? me->fd_cloexec[fd / 64u] | bit : me->fd_cloexec[fd / 64u] & ~bit;
        tf->x[10] = 0;
    } else if (there) {
        tf->x[10] = me->fd_cloexec[fd / 64u] >> (fd % 64u) & 1u;
    }
    spin_unlock(lock);
    return there; /* a descriptor that is not open: the usual way says EBADF */
}

bool uspace_fault_without_the_lock(struct trapframe *tf) {
    struct uproc *me = sched_current_proc();
    uint32_t want = tf->scause == EXC_STORE_PAGE_FAULT ? PROT_WRITE : PROT_READ;
    const struct vma *region;
    struct spinlock *lock;
    bool served = false;
    if (!space_locks_on || me == NULL || me->pt.root == NULL || me->shares_pt || swap_enabled() ||
        sched_current_is_ended() || sched_signal_pending()) {
        declined_why[me != NULL && me->shares_pt ? 8 : 9]++;
        return false;
    }
    lock = space_lock_of(me);
    KCOST_VOID(KCOST_FAULT_FREE, spin_lock(lock));
    region = KCOST(KCOST_FAULT_LOCKED, file_region_at(me, tf->stval, want));
    if (region != NULL) {
        served = KCOST(KCOST_FAULT_FILE, back_a_file_page(me, region, tf->stval & ~(virt_t)(PAGE_SIZE - 1u)));
    } else {
        region = plain_region_at(me, tf->stval, want);
        if (region != NULL) {
            served = back_a_fresh_page(me, tf->stval & ~(virt_t)(PAGE_SIZE - 1u), region->prot);
        }
    }
    spin_unlock(lock);
    __atomic_add_fetch(served ? &fresh_without_the_lock : &fresh_declined, 1u, __ATOMIC_RELAXED);
    return served;
}

void uspace_space_locks(bool on) {
    space_locks_on = on;
    if (on) {
        klock_set_companion(take_the_space_lock, give_the_space_lock);
    }
}

void uspace_space_lock_counts(uint64_t *served, uint64_t *declined) {
    *served = __atomic_load_n(&fresh_without_the_lock, __ATOMIC_RELAXED);
    *declined = __atomic_load_n(&fresh_declined, __ATOMIC_RELAXED);
}

/* Mappings placed on a range the address-space record says is taken. Always
 * a bug: the placement asked the record for a free range and got one that
 * is not, and a reservation with no pages is the case nothing else sees. */
static uint32_t misplaced_mappings;

uint32_t uspace_misplaced_mappings(void) {
    return misplaced_mappings;
}

/* Live pages a `MAP_FIXED` mapping threw away. Legitimate on its own, and
 * evidence when the program doing it believes the range was never used. */
static uint32_t fixed_over_live;

uint32_t uspace_fixed_over_live(void) {
    return fixed_over_live;
}

/* Live pages destroyed by a mapping nobody insisted on. Always a bug. */
static uint32_t replaced_pages;

uint32_t uspace_replaced_pages(void) {
    return replaced_pages;
}

/* Records the regions a process is given before it runs a single
 * instruction: its stack and the page its signal handlers return through.
 *
 * **Neither is made by `mmap`, and both are in the window `mmap` places
 * into.** The address-space record only knew about mappings the program
 * asked for, so a gap search handed out the stack's own addresses — the
 * first allocation a Go runtime made landed on the stack it was running on,
 * and the program jumped to nothing. A record of the address space has to
 * include everything in it, not everything the program requested. */
/* The stack. **Every** build path makes one, at the same address, and no
 * path asks `mmap` for it — which is exactly why it has to be recorded by
 * each of them rather than by the one that happened to be written first. */
static void record_stack(struct uproc *p) {
    uint64_t most = (uint64_t)USER_STACK_LIMIT_PAGES * PAGE_SIZE;
    uint64_t least = (uint64_t)USER_STACK_PAGES * PAGE_SIZE; /* what is mapped already */
    uint64_t want = p->rlim_stack_soft == 0 ? most : p->rlim_stack_soft & ~(PAGE_SIZE - 1u);
    virt_t stack_low;
    want = want < least ? least : (want > most ? most : want);
    stack_low = p->stack_top - want;
    (void)vma_insert(&p->vmas, stack_low, p->stack_top, PROT_READ | PROT_WRITE, VMA_GROWSDOWN);
}

/* The page signal handlers return through, which only the ELF path maps —
 * so only that path records it. Recording it for a program that has none
 * would be a region with nothing behind it, and demand paging answers a
 * touch of such a region with a blank page instead of the fault it
 * deserves. A record must describe the address space, in both directions. */
static void record_trampoline(struct uproc *p) {
    (void)vma_insert(&p->vmas, p->trampoline, p->trampoline + PAGE_SIZE,
                     PROT_READ | PROT_EXEC, 0);
}

/* The vDSO's two pages, recorded as the trampoline is and for its reason. */
static void record_vdso(struct uproc *p) {
    phys_t data = 0, image = 0;
    if (vdso_frames(&data, &image)) {
        (void)vma_insert(&p->vmas, vdso_at(p) - PAGE_SIZE, vdso_at(p), PROT_READ, 0);
        (void)vma_insert(&p->vmas, vdso_at(p), vdso_at(p) + PAGE_SIZE, PROT_READ | PROT_EXEC, 0);
    }
}

static void record_fixed_regions(struct uproc *p) {
    record_stack(p);
    record_trampoline(p);
    record_vdso(p);
}

/* ── fork ──────────────────────────────────────────────────────────────── */

static void published_removal(const struct uproc *p);

/* One page of a parent's address space, given to a child **copy-on-write**.
 *
 * A writable page becomes read-only in *both*, with `PTE_COW` set so the
 * fault handler knows the next store is a copy to make rather than a
 * program's mistake. A read-only page is simply shared: neither can write
 * it, so there is nothing to copy. Either way the frame gains a holder, so
 * whichever process lets go first does not take it from the other.
 *
 * The parent's entry changes, which is a *removal* of rights, so it has to
 * reach every hart before either process runs again — the caller does that
 * once for the whole address space rather than once per page. */
/* Whether `fork` hands over the pages no region claims (on; see
 * `uspace_set_fork_leaves`), and whether a page at a time as it used to. */
static bool fork_gives_every_leaf = true, fork_gives_leaf_by_leaf;

/* What `give_every_mapped_page` carries through the page-table walk. */
struct handing_over {
    struct uproc *child;
    struct uproc *parent;
};

static int give_page_cow(struct uproc *child, struct uproc *parent, virt_t va);

/* One leaf of the parent's tables, given to the child if it has none there.
 *
 * Skips a page the region pass has already handed over — `give_page_cow`
 * would map it a second time and `pgtable_map` refuses an existing entry,
 * which would fail the whole fork rather than the page. */
static int give_this_leaf(void *ctx, virt_t va, phys_t pa, uint64_t prot, uint64_t size) {
    struct handing_over *h = ctx;
    phys_t already = 0;
    uint64_t flags = 0, span = 0;
    (void)pa;
    if ((prot & (PTE_U | PTE_HELD)) == 0 || size != PAGE_SIZE) {
        return KERR_OK; /* the kernel's own, or a large page the regions own */
    }
    if (pgtable_lookup(&h->child->pt, va, &already, &flags, &span)) {
        return KERR_OK;
    }
    return give_page_cow(h->child, h->parent, va);
}

/* Gives the child every user page the parent has mapped.
 *
 * **Because the regions are not the whole truth.** A program's segments are
 * mapped by the loader and never recorded, so the region pass above hands
 * over the stack and the heap and silently omits the text — and the child
 * then dies on an instruction page fault at its own entry point, before its
 * first instruction, with no output at all. The page tables know what is
 * really there, so this walks them.
 *
 * It runs *after* the region pass rather than instead of it, because that
 * pass also takes the file references a region carries and handles the
 * megapage case; this one is only concerned with pages nobody gave.
 */
/* Whether `fork` also hands over pages no region claims.
 *
 * **On by default.** It fixes a real bug — a forked child dies on an
 * instruction page fault at its own entry, because the region record does
 * not mention a program's text. It was held behind a flag because it made
 * beat-time kernel code fault on device memory thousands of times a boot;
 * those faults were the kernel's own, from two causes now fixed — a table
 * torn down while harts still had it loaded, and the kernel running at two
 * addresses at once — and with both gone the board shows none with this on.
 * `minikern.noforkleaves` puts the old behaviour back, as the control. */
void uspace_set_fork_leaves(bool on) {
    fork_gives_every_leaf = on;
}

void uspace_set_fork_leaf_by_leaf(bool on) {
    fork_gives_leaf_by_leaf = on;
}

static int count_the_new_holder(void *ctx, phys_t pa) {
    (void)ctx;
    return mem_share_page(pa);
}

/* Both tables in one pass (`pgtable_give_leaves`); `minikern.forkbyleaf` is
 * the way it was, a lookup and a map a page, as the control. */
static int give_every_mapped_page(struct uproc *child, struct uproc *parent) {
    struct handing_over h = {.child = child, .parent = parent};
    struct pgtable_giving g = {.to = &child->pt, .from = &parent->pt, .below = USER_TOP, .took = count_the_new_holder};
    if (fork_gives_leaf_by_leaf) {
        return pgtable_for_each_leaf(&parent->pt, USER_TOP, give_this_leaf, &h);
    }
    return pgtable_give_leaves(&g);
}

static int give_page_cow(struct uproc *child, struct uproc *parent, virt_t va) {
    phys_t phys = 0;
    uint64_t prot = 0, size = 0;
    int rc;
    if (!pgtable_lookup(&parent->pt, va, &phys, &prot, &size)) {
        return KERR_OK; /* a hole: nothing to give */
    }
    if ((prot & (PTE_U | PTE_HELD)) == 0) {
        return KERR_OK; /* the kernel's own mapping, shared another way */
    }
    if ((prot & PTE_W) != 0) {
        uint64_t shared = (prot & ~PTE_W) | PTE_COW;
        (void)pgtable_unmap(&parent->pt, va);
        rc = pgtable_map(&parent->pt, va, phys, PAGE_SIZE, shared);
        rc = rc != KERR_OK ? rc : pgtable_map(&child->pt, va, phys, PAGE_SIZE, shared);
    } else {
        rc = pgtable_map(&child->pt, va, phys, PAGE_SIZE, prot);
    }
    return rc != KERR_OK ? rc : mem_share_page(phys);
}

/* One page of a shared device mapping, given to a child as **the same
 * frame with the same rights** — not copy-on-write, which would give the
 * child a private copy on its first store and make the "shared" mapping
 * private after `fork`, the opposite of what `MAP_SHARED` promises. */
static int give_page_shared(struct uproc *child, struct uproc *parent, virt_t va) {
    phys_t phys = 0;
    uint64_t prot = 0, size = 0;
    int rc;
    if (!pgtable_lookup(&parent->pt, va, &phys, &prot, &size)) {
        return KERR_OK; /* never touched: the child faults its own in */
    }
    phys &= ~(phys_t)(PAGE_SIZE - 1u);
    rc = mem_share_page(phys);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = pgtable_map(&child->pt, va, phys, PAGE_SIZE, prot);
    if (rc != KERR_OK) {
        (void)mem_free_pages(phys, 1);
        return rc;
    }
    shared_pages++;
    return KERR_OK;
}

/* Gives a child every region the parent has, page by page. */
/* One of a parent's 2 MiB pages, given to a child by **copying it**.
 *
 * Copy-on-write would be better and is not what this does. The mark lives
 * in the page-table entry, and for a megapage there is one entry over 512
 * frames — so a copy-on-write fault would have to copy all 2 MiB anyway,
 * or split the page into 4 KiB entries and stop being what the program
 * asked for. Copying at `fork` is 2 MiB of memcpy per huge page the parent
 * has touched, paid once and predictably, instead of the same work paid at
 * an unpredictable moment plus the machinery to decide.
 *
 * An untouched block is not copied: with demand paging a huge mapping is
 * mostly nothing, and the child faults its own blocks in from its own
 * record. */
static int give_megapage(struct uproc *child, struct uproc *parent, virt_t at, uint32_t prot) {
    phys_t from = 0, to = 0;
    uint64_t flags = 0, size = 0;
    int rc;
    if (!pgtable_lookup(&parent->pt, at, &from, &flags, &size) || size != MEGAPAGE_SIZE) {
        return KERR_OK;
    }
    from &= ~(phys_t)(MEGAPAGE_SIZE - 1u);
    rc = mem_alloc_user_pages(MEGAPAGE_PAGES, MEGAPAGE_PAGES, &to);
    if (rc != KERR_OK) {
        return rc;
    }
    copy_to_frames(to, frame_at(from), MEGAPAGE_SIZE);
    rc = pgtable_map(&child->pt, at, to, MEGAPAGE_SIZE, prot_bits(prot));
    if (rc != KERR_OK) {
        mem_free_pages(to, MEGAPAGE_PAGES);
        return rc;
    }
    huge_pages++;
    return KERR_OK;
}

/* One of the parent's regions, given to the child page by page: a huge
 * region's blocks copied, a shared device region's frames shared, and
 * everything else copy-on-write. `r` is the parent's, which this does not
 * change — the child's record is a copy made before. */
/* A private region of ordinary pages needs nothing page by page here: the
 * pass over both tables that follows gives every such page, the same way
 * (`pgtable_give_leaves`), without a lookup and two maps for each. Only the
 * shared and the huge are given here, each in its own way. */
static bool left_to_the_leaf_pass(const struct vma *r) {
    return (r->flags & (VMA_HUGE | VMA_SHARED)) == 0 && fork_gives_every_leaf && !fork_gives_leaf_by_leaf;
}

static int give_region(struct uproc *child, struct uproc *parent, const struct vma *r) {
    bool huge = (r->flags & VMA_HUGE) != 0;
    bool shared = (r->flags & VMA_SHARED) != 0;
    /* **The child's own reference.** Its region set is a copy of the
     * parent's, pointers and all, so without this the two processes
     * would share one reference and whichever let go first would take
     * the file's bytes out from under the other. */
    if (r->file != NULL) {
        (void)file_get((struct file *)r->file);
    }
    /* Copy-on-write works page by page, so a transparent megapage is
     * split before it is shared: the child gets each of its pages. */
    if (!huge && split_huge_in(parent, r->start, r->end) != KERR_OK) {
        return KERR_NOMEM;
    }
    for (virt_t at = r->start; !(left_to_the_leaf_pass(r)) && at < r->end;) {
        /* Over what the parent never touched in one step, not page by page:
         * a runtime reserves regions far larger than it uses, and this is
         * the same per-4 KiB walk that held the lock ~60 ms in `mmap`. */
        uint64_t empty = pgtable_empty_span(&parent->pt, at);
        int rc;
        if (empty != 0) {
            at += empty;
            continue;
        }
        rc = huge     ? give_megapage(child, parent, at, r->prot)
             : shared ? give_page_shared(child, parent, at)
                      : give_page_cow(child, parent, at);
        if (rc != KERR_OK) {
            return rc;
        }
        at += huge ? MEGAPAGE_SIZE : PAGE_SIZE;
    }
    return KERR_OK;
}

static int give_the_break(struct uproc *child, struct uproc *parent) {
    int rc = KERR_OK;
    for (virt_t at = parent->brk_floor; rc == KERR_OK && at < parent->brk; at += PAGE_SIZE) {
        rc = give_page_cow(child, parent, at);
    }
    return rc;
}

static int give_address_space(struct uproc *child, struct uproc *parent) {
    for (uint32_t i = 0; i < parent->vmas.n; i++) {
        int rc = give_region(child, parent, &parent->vmas.v[i]);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    /* Every leaf, the break's included. Without that pass (the control) the
     * break is walked by itself, as it is not recorded as a region. **Never
     * both**: the second found the child's page there already, and no process
     * with a heap on its break could fork (EEXIST, 2026-12-19). */
    return fork_gives_every_leaf ? give_every_mapped_page(child, parent) : give_the_break(child, parent);
}

/* A real `fork`: the child gets an address space **of its own**.
 *
 * Of its own, and initially made of the parent's pages: every writable page
 * is marked read-only and copy-on-write in both, so the first store by
 * either produces a private copy and nothing else is copied at all. A
 * process that forks and immediately execs copies nothing but page tables.
 *
 * This is what `uspace_fork_shared` is not. That one hands the child the
 * parent's tables and requires the parent to be suspended until the child
 * execs — which is `vfork`, and which cannot support a parent that keeps
 * running. Isolation is the point: after this, neither process can reach
 * the other's memory, whatever either of them does.
 *
 * The parent's own entries lose their write bit here, so the change is a
 * removal and must reach every hart before the parent runs again
 * (`published_removal`). Doing it once for the whole address space rather
 * than per page is the difference between one firmware call and thousands. */
int uspace_fork(struct uproc *child, struct uproc *parent) {
    struct pt_mem mem = {.alloc = proc_alloc, .free = proc_free, .to_virt = proc_to_virt};
    uint32_t pid = child->pid;
    int rc;
    /* The filters first, for the reason given in `uspace_fork_shared`: it
     * is the step that can fail, and failing before anything is built
     * leaves nothing to undo. */
    if (!seccomp_inherit(child, parent)) {
        return KERR_NOMEM;
    }
    child->pt = (struct pgtable){0};
    rc = pgtable_create(&child->pt, &mem);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = vma_copy(&child->vmas, &parent->vmas);
    if (rc != KERR_OK) {
        pgtable_destroy(&child->pt);
        return rc;
    }
    child->shares_pt = false;
    child->entry = parent->entry;
    child->stack_top = parent->stack_top;
    child->brk = parent->brk;
    child->brk_floor = parent->brk_floor;
    child->mmap_next = parent->mmap_next;
    /* **The layout is the parent's, not a fresh one.** A fork shares its
     * parent's address space contents, so a child with its own stack
     * address would be told its stack is somewhere the pages are not. */
    child->stack_top = parent->stack_top;
    child->trampoline = parent->trampoline;
    child->mmap_floor = parent->mmap_floor;
    child->pid = pid;
    child->parent_pid = parent->pid;
    child->pgid = parent->pgid;
    child->sid = parent->sid;
    child->uid = parent->uid;
    child->gid = parent->gid;
    child->euid = parent->euid;
    child->suid = parent->suid;
    child->egid = parent->egid;
    child->sgid = parent->sgid;
    child->desktop = parent->desktop;
    copy_name(child->name, parent->name);
    kobject_set_name(&child->object, child->name);
    copy_path(child->exe, parent->exe);
    child->exe_ino = parent->exe_ino, child->exe_size = parent->exe_size;
    /* Capabilities and the syscall filter both cross `fork` unchanged: a
     * child that lost its parent's confinement would be an escape, and one
     * that lost its capabilities could not do the work it was forked for. */
    child->caps = parent->caps;
    child->rlim_nofile_soft = parent->rlim_nofile_soft;
    child->rlim_nofile_hard = parent->rlim_nofile_hard;
    child->rlim_nproc_soft = parent->rlim_nproc_soft;
    child->rlim_nproc_hard = parent->rlim_nproc_hard;
    child->rlim_stack_soft = parent->rlim_stack_soft;
    child->rlim_stack_hard = parent->rlim_stack_hard;
    /* **The credential and the environment a child is born into.**
     *
     * Added together with the syscalls that set them, because this list is
     * exactly where such a field goes missing: a `chdir` a child did not
     * inherit, or a `umask` reset by a fork, is a setting that works until
     * something forks and then silently does not. The groups are the same
     * argument with a security edge — a child that lost its parent's
     * supplementary groups would quietly have *less* access, and one that
     * lost a *cleared* list would quietly have more. */
    child->umask = parent->umask;
    child->ngroups = parent->ngroups;
    for (uint32_t g = 0; g < PROC_MAX_GROUPS; g++) {
        child->groups[g] = parent->groups[g];
    }
    for (uint32_t c = 0; c < sizeof child->cwd; c++) {
        child->cwd[c] = parent->cwd[c];
    }
    for (uint32_t i = 0; i < SIG_COUNT; i++) {
        child->actions[i] = parent->actions[i];
    }
    rc = give_address_space(child, parent);
    rc = rc != KERR_OK ? rc : share_kernel_mappings(&child->pt);
    if (rc != KERR_OK) {
        pgtable_destroy(&child->pt);
        return rc;
    }
    child->built = true;
    published_removal(parent);
    return fd_copy_table(child, parent);
}

/* Where to put a mapping the caller did not insist on.
 *
 * **The address space answers this, not the page tables.** A hint is
 * honoured when the whole range is free and inside user space, and
 * otherwise a gap is found — and "free" has to include ranges that have no
 * pages, which is what a `PROT_NONE` reservation is. Asking the page tables
 * could not see one, so a mapping could be placed inside a runtime's
 * reserved arena and then mapped over when the runtime committed it.
 *
 * `vma_find_free` takes the hint and the window and does both cases, which
 * is why the bump cursor is gone: a cursor can only ever move forwards, so
 * it could not step over a reservation without eventually walking off the
 * end of user space. */
#define LOWEST_MAPPING 0x10000ull /* Linux's mmap_min_addr: a null pointer stays a fault */

/* Whether a hint below the mapping window can be taken as it is. A loader
 * asks this way for the addresses a program was linked at (`ld.so --list`),
 * and refuses to go on when it is given others. The break and the loader's
 * own segments are not in the record, so the tables are asked too. */
static bool low_hint_is_free(const struct uproc *p, virt_t at, virt_t bytes) {
    if ((at & (PAGE_SIZE - 1u)) != 0 || at < LOWEST_MAPPING || at >= p->mmap_floor ||
        bytes > p->mmap_floor - at || !vma_range_free(&p->vmas, at, at + bytes) ||
        (at < p->brk && at + bytes > p->brk_floor)) {
        return false;
    }
    for (virt_t va = at; va < at + bytes;) {
        uint64_t empty = pgtable_empty_span(&p->pt, va);
        if (empty == 0) {
            return false;
        }
        va += empty;
    }
    return true;
}

static virt_t place_mapping(struct uproc *p, virt_t at, uint64_t pages, virt_t align) {
    virt_t bytes = pages * PAGE_SIZE;
    virt_t chosen = 0;
    if (low_hint_is_free(p, at, bytes) && (align <= 1u || at % align == 0)) {
        return at;
    }
    if (vma_find_free(&p->vmas, bytes, at, p->mmap_floor, p->stack_top, align, &chosen) !=
        KERR_OK) {
        return 0;
    }
    /* **The placement, checked against the record it came from.**
     *
     * The gap every other counter here leaves. `replaced_pages` notices a
     * placement that destroys *mapped* pages, which cannot see the case
     * that matters most: a `PROT_NONE` reservation has no pages at all, so
     * a mapping placed inside a runtime's reserved heap arena looks like it
     * landed on empty space — and the runtime then commits that arena over
     * the top of whatever was put there, or puts two arenas in one place.
     * From outside, that is objects being freed while they are still in
     * use, which is exactly the shape of §0's corruption.
     *
     * So the answer is checked rather than trusted: `vma_find_free` has
     * just said this range is free, and the record is asked again. */
    if (!vma_range_free(&p->vmas, chosen, chosen + bytes)) {
        misplaced_mappings++;
    }
    return chosen;
}

/* A page-table change must reach the harts that could be using it.
 *
 * This is the one piece of SMP that is invisible until it is wrong. A stale
 * translation does not fault: the hart reads the **wrong page**, so the
 * program sees a value that was never written there and faults later, at an
 * address that means nothing. It cost one such fault to find — a wild
 * pointer `0x2148f0180003` in the middle of the heap, reproducible only
 * under load, on a machine where the hart that changed the mapping was the
 * only one that could see the change.
 *
 * **Two functions, because the two directions are not symmetrical.**
 * Removing or narrowing a mapping must reach every hart at once: a stale
 * entry there grants access that is supposed to be gone, and the page may
 * already have been handed to something else. Adding one need only reach
 * this hart: the worst a stale entry can say is "absent" for something that
 * is now present, and the hart that trips over that fences locally and
 * retries (`retry_after_stale_translation`).
 *
 * The difference is not a micro-optimisation. A garbage collector maps
 * constantly and unmaps rarely, and broadcasting on every map turned a 1.6x
 * parallel speedup into 0.6x — slower than running on one hart.
 *
 * **"Every hart" is every hart that has p's table loaded** (2026-12-21, E2.2).
 * A hart that has not loaded it holds none of its translations: loading a
 * table is `csrw satp` + `sfence.vma`, and which table each hart has is kept
 * with the load, under the kernel lock that this runs under too. Fencing all
 * of them cost a program that maps and unmaps buffers each frame (Mesa) 43
 * firmware interrupts a frame, on harts that were idle or ran others.
 * `minikern.tlbeveryone` is the control. */
static bool fence_removals_everywhere;

void uspace_fence_removals_everywhere(bool on) {
    fence_removals_everywhere = on;
}

static void published_removal(const struct uproc *p) {
    uint64_t caller = klock_tag_now();
    klock_tag(KLOCK_TAG_STEP + 0x99u); /* inside the remote fence: a `KLOCK STUCK` holder here waits on the firmware */
    if (fence_removals_everywhere) {
        mmu_flush_tlb_everywhere();
    } else {
        mmu_flush_tlb_on(sched_harts_with_space(p));
    }
    klock_tag(caller);
}

/* Whether an addition is broadcast too. Off by default — see above — and a
 * knob rather than a constant because "is the cheap asymmetry sound?" is a
 * question only a four-hart machine can answer, and answering it needs the
 * expensive version to compare against. */
static bool broadcast_additions;

void uspace_broadcast_additions(bool on) {
    broadcast_additions = on;
}

static void published_addition(void) {
    if (broadcast_additions) {
        mmu_flush_tlb_everywhere();
        return;
    }
    mmu_flush_tlb_local();
}

/* Whether a mapping may have the addresses it insists on.
 *
 * `MAP_FIXED` replaces whatever is there, which is how a runtime commits
 * part of a reservation it already holds. `MAP_FIXED_NOREPLACE` is the same
 * insistence with the opposite answer to a collision — `EEXIST` rather than
 * destruction — and that is the whole reason it exists: without it a
 * program's only way to find out whether an address was free was to take
 * it, and a wrong guess cost whatever was there.
 *
 * The bound is written as a subtraction because the addition **wraps**. It
 * used to read `at + pages * PAGE_SIZE > USER_STACK_TOP`, and an address a
 * few pages below 2^64 wrapped past zero and compared as being inside user
 * space. Nothing reached the page tables — they refuse a non-canonical
 * address — so the check was wrong without being a hole, which is the kind
 * that survives. */
static int fixed_is_allowed(struct uproc *p, const struct uspace_mapping *m, uint64_t pages) {
    uint64_t bytes = pages * PAGE_SIZE;
    if ((m->at & (PAGE_SIZE - 1u)) != 0 || m->at == 0 || m->at >= p->stack_top ||
        bytes > p->stack_top - m->at) {
        return KERR_INVAL;
    }
    if (m->noreplace && !vma_range_free(&p->vmas, m->at, m->at + bytes)) {
        return KERR_EXIST;
    }
    return KERR_OK;
}

/* Whether every mapping is backed at `mmap` whatever the caller asked.
 *
 * The behaviour this kernel had before demand paging, as a knob: if §0's
 * race survives with every page backed up front, the fault path is not
 * where it lives — and that path is where `back_one_page`, the validator's
 * `make_present`, the local-only TLB flush and the publish barrier all are.
 * A large bisect for one line of configuration. */
static bool back_everything_eagerly;

void uspace_back_eagerly(bool on) {
    back_everything_eagerly = on;
}

/* How many pages were backed at `mmap` because the caller asked for them to
 * be, rather than on first touch. */
static uint64_t populated_pages;

uint64_t uspace_populated_pages(void) {
    return populated_pages;
}

/* Backs a whole mapping now, for a caller that would rather pay up front
 * than take a fault per page (`MAP_POPULATE`, and `MAP_LOCKED`, which on
 * Linux populates as part of locking).
 *
 * **Advisory, here as there**: running out of memory part-way does not fail
 * the mapping, because the pages that did not get one will be faulted in
 * exactly as they would have been without the flag. A reservation has
 * nothing to populate — `PROT_NONE` means there is deliberately nothing
 * there — so it is left alone rather than quietly given pages. */
static void populate(struct uproc *p, virt_t base, uint64_t pages, uint32_t prot) {
    const struct vma *r = vma_find(&p->vmas, base);
    bool shared = r != NULL && (r->flags & VMA_SHARED) != 0;
    if (prot == 0) {
        return;
    }
    for (uint64_t i = 0; i < pages; i++) {
        /* A shared region's pages are the device's, never fresh zeroes. The
         * region is looked up again each time: backing does not change the
         * record, but a pointer into it is only good until the next insert. */
        int rc = shared ? back_shared_page(p, vma_find(&p->vmas, base), base + i * PAGE_SIZE)
                        : back_one_page(p, base + i * PAGE_SIZE, prot);
        if (rc != KERR_OK && rc != KERR_EXIST) {
            return;
        }
        populated_pages++;
    }
}

/* Takes the addresses a new mapping is about to occupy.
 *
 * A mapping the caller did *not* insist on must never replace anything — it
 * was placed somewhere free — so when it does, that is a placement bug
 * destroying live memory, and it is counted rather than left to be inferred
 * from the program misbehaving later.
 *
 * **Unmapped, and not re-backed.** This used to back each page here, which
 * is what made a large mapping cost all of its pages the moment it was
 * asked for; the first touch of each page faults into `back_on_demand`
 * instead. The pages still have to go: a fixed mapping replaces what was
 * there, and leaving the old frame mapped under a new region's rights would
 * be the previous contents showing through a fresh mapping, which a caller
 * is entitled to assume is zero.
 *
 * `drop_pages` and not `uspace_unmap`, because the record is the caller's
 * to rewrite — it removes and re-inserts the whole range. Going through
 * `munmap`'s half would remove the record a page at a time, splitting a
 * region once per page on the way. */
static void clear_the_range(struct uproc *p, bool fixed, virt_t base, uint64_t pages) {
    /* **One walk over the range, not one per page.** It was a page-table
     * lookup, a huge-page edge check and a swap check for every 4 KiB —
     * 16,384 of each for a Go arena's 64 MiB `MAP_FIXED`, ~40 ms with the
     * kernel lock held — and the range is usually empty. `drop_pages`
     * strides over empty spans and says how many pages it dropped.
     *
     * The counts mean what they did: a fixed mapping over live pages is
     * counted separately from a placement that landed on them, because the
     * first is the program's to ask for and the second would be this
     * kernel's placement telling a runtime that taken addresses were free. */
    uint64_t dropped = 0;
    (void)drop_pages_counted(p, base, pages * PAGE_SIZE, &dropped);
    if (fixed) {
        fixed_over_live += dropped;
    } else {
        replaced_pages += dropped;
    }
}

/* Writes the new region into the address-space record, whatever its rights
 * are: a reservation is a range that is spoken for, and the whole point of
 * the set is that it says so. A fixed mapping replaces what was there, so
 * the old regions go first.
 *
 * **A mapping that cannot be recorded is refused**, and the pages it had
 * been given are handed back. An unrecorded region is worse than a failed
 * `mmap`: the next gap search cannot see it, so it hands the same addresses
 * out again and two allocations share pages. A program that is told
 * `ENOMEM` can cope; one that is given memory somebody else is using
 * cannot. The failure is silent and total — measured, a kernel that kept
 * going here stopped producing any output at all. */
/* Lets go of the file a region was reading from.
 *
 * `note_the_file` is passed to `vma_remove` everywhere, because **every** way a region
 * disappears is a reference the kernel stops holding — and the one place
 * that forgets is the one that frees a file's bytes while a mapping is
 * still faulting pages out of them. The core calls it with the region
 * rather than its range for exactly this reason. */
/* The other half of a file-backed region `vma.c` cut: its own reference. */
static void hold_the_half(const struct vma *half) {
    (void)file_get((struct file *)half->file);
}

void uspace_install_hooks(void) {
    vma_set_split_hook(hold_the_half);
    vma_set_memory(kzalloc, kfree);
}

/* The files that regions being removed held, until the removal is over.
 *
 * **A file is not let go inside `vma_remove`.** Letting the last reference
 * go releases the object behind it, and that may sleep (a GPU buffer given
 * back, a shared file written out). Another thread then maps or unmaps,
 * the regions move in their array, and the removal went on at its old
 * index: it deleted the record of whatever region had come to stand there.
 * That mapping's pages stayed and worked until the next `mmap` was put on
 * top of it, as the addresses now looked free (2026-12-27: Firefox drawing
 * on the GPU died one start in three, a thread's stack placed over a buffer
 * of the main thread's; `docs/ui/firefox-port.md`). The hook only counts
 * what is owed, on the file itself so that no memory is needed, and the
 * caller gives it back when the set is whole and the pages are gone. */
struct files_going {
    struct file *first;
};

static void note_the_file(void *ctx, const struct vma *v) {
    struct files_going *going = ctx;
    struct file *f = v->file;
    if (f == NULL) {
        return;
    }
    if (f->going == 0) {
        f->next_going = going->first;
        going->first = f;
    }
    f->going++;
}

/* Gives back what `note_the_file` counted. Each file is taken off the list
 * before it is let go: the release may sleep, and a removal by another
 * thread meanwhile counts on a file that is on nobody's list afresh. */
static void let_the_files_go(struct files_going *going) {
    while (going->first != NULL) {
        struct file *f = going->first;
        uint32_t owed = f->going;
        going->first = f->next_going;
        f->next_going = NULL;
        f->going = 0;
        file_put_many(f, owed);
    }
}

/* The same for every region a process still holds, which is what ending or
 * replacing an address space has to do. */
static void drop_every_file(struct uproc *p) {
    for (uint32_t i = 0; i < p->vmas.n; i++) {
        if (p->vmas.v[i].file != NULL) {
            file_put((struct file *)p->vmas.v[i].file);
            p->vmas.v[i].file = NULL;
        }
    }
}

static int record_the_mapping(struct uproc *p, virt_t base, uint64_t pages, uint32_t prot,
                              uint32_t flags, struct file *file, uint64_t offset) {
    struct files_going going = {NULL};
    bool recorded = vma_remove(&p->vmas, base, base + pages * PAGE_SIZE, note_the_file, &going) == KERR_OK &&
                    vma_insert_backed(&p->vmas, base, base + pages * PAGE_SIZE, prot, flags, file, offset) == KERR_OK;
    if (!recorded) {
        unrecorded_regions++;
        (void)drop_pages(p, base, pages * PAGE_SIZE);
    }
    let_the_files_go(&going);
    return recorded ? KERR_OK : KERR_NOMEM;
}

int uspace_map(struct uproc *p, const struct uspace_mapping *m, virt_t *out) {
    uint64_t pages = 0;
    virt_t base;
    int rc;
    if (p == NULL || m == NULL || out == NULL || m->bytes == 0) {
        return KERR_INVAL;
    }
    if (!page_count(m->bytes, &pages)) {
        return KERR_NOMEM; /* longer than the address space */
    }
    if (m->fixed) {
        rc = fixed_is_allowed(p, m, pages);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    base = m->fixed ? m->at : place_mapping(p, m->at, pages, m->huge ? MEGAPAGE_SIZE : 0u);
    if (base == 0) {
        return KERR_NOMEM;
    }
    clear_the_range(p, m->fixed, base, pages);
    rc = record_the_mapping(p, base, pages, m->prot,
                            (m->huge ? VMA_HUGE : 0u) | (m->shared ? VMA_SHARED : 0u) |
                                (m->no_write ? VMA_NOWRITE : 0u),
                            m->file,
                            m->offset);
    if (rc != KERR_OK) {
        return rc;
    }
    if (m->populate || back_everything_eagerly) {
        populate(p, base, pages, m->prot);
    }
    *out = base;
    published_addition();
    return KERR_OK;
}

/* Drops the pages backing a range and leaves the address-space record
 * alone.
 *
 * The two halves of unmapping are separate because its callers want
 * different ones. A fixed `mmap` drops pages and then records a *new*
 * region over the same addresses; `mprotect` to `PROT_NONE` drops the pages
 * of a region that is still there as a reservation; a shrinking `brk` drops
 * pages below the break, which the record never described. Only `munmap`
 * wants both, and that is `uspace_unmap`. */
static int drop_pages(struct uproc *p, virt_t at, uint64_t bytes) {
    uint64_t dropped = 0;
    return drop_pages_counted(p, at, bytes, &dropped);
}

/* **Frames taken out of the tables, not yet the allocator's.** A frame may
 * not be handed back until every hart has been told its mapping is gone: a
 * hart could still write through a stale translation into memory that now
 * belongs to something else. Telling them is a call into the firmware, and
 * one for every page made an unmap of a few megabytes a 6 ms hold of the
 * kernel lock (plan K4.2). So the frames wait here, and one telling covers
 * up to a batch of them. */
#define FRAMES_A_TELLING 32u
struct frames_waiting {
    struct {
        phys_t phys;
        uint32_t pages;
    } frame[FRAMES_A_TELLING];
    uint32_t n;
};

/* Every hart told, then the waiting frames given back. */
static void give_back_the_waiting(const struct uproc *p, struct frames_waiting *w) {
    if (w->n == 0) {
        return;
    }
    published_removal(p);
    for (uint32_t i = 0; i < w->n; i++) {
        mem_free_pages(w->frame[i].phys, w->frame[i].pages);
    }
    w->n = 0;
}

static void give_back_later(const struct uproc *p, struct frames_waiting *w, phys_t phys, uint32_t pages) {
    w->frame[w->n].phys = phys;
    w->frame[w->n].pages = pages;
    if (++w->n == FRAMES_A_TELLING) {
        give_back_the_waiting(p, w);
    }
}

/* `drop_pages`, saying how many mapped 4 KiB pages it dropped. */
static int drop_pages_counted(struct uproc *p, virt_t at, uint64_t bytes, uint64_t *dropped) {
    uint64_t pages = 0;
    struct frames_waiting waiting = {.n = 0};
    int rc;
    if ((at & (PAGE_SIZE - 1u)) != 0 || !page_count(bytes, &pages)) {
        return KERR_INVAL;
    }
    /* A megapage named in part is split first: dropping it whole took the
     * program's neighbouring data with it (`MADV_DONTNEED` of 4 KiB zeroed
     * 2 MiB). One named whole is dropped whole below. */
    rc = split_huge_edges(p, at, at + pages * PAGE_SIZE);
    if (rc != KERR_OK) {
        return rc;
    }
    for (virt_t va = at; va < at + pages * PAGE_SIZE;) {
        phys_t phys = 0;
        uint64_t flags = 0, size = 0;
        uint64_t span = pgtable_empty_span(&p->pt, va);
        if (span != 0) {
            va += span; /* nothing here, nor in the rest of the span */
            continue;
        }
        if (!pgtable_lookup(&p->pt, va, &phys, &flags, &size)) {
            /* **A page that is out in swap still costs a slot.** Unmapping
             * it has to give that slot back, or a program that pages memory
             * out and then frees it fills the swap file with pages nobody
             * will ever ask for. The entry is not a mapping, so the loop
             * above cannot see it — which is exactly why this is here. */
            uint32_t slot = 0;
            if (pgtable_swapped_slot(&p->pt, va, &slot)) {
                swap_release(slot);
                (void)pgtable_unmap(&p->pt, va);
            }
            va += PAGE_SIZE;
            continue;
        }
        /* **However big the mapping is.** A 2 MiB page is one entry over
         * 512 frames, and `pgtable_lookup` reports the physical address
         * *inside* it — so freeing the value it returns would hand back one
         * frame from the middle of a block and leak the rest, while
         * unmapping took all 512 out of the address space. The base and the
         * count both come from the span. */
        span = size < PAGE_SIZE ? PAGE_SIZE : size;
        phys &= ~(phys_t)(span - 1u);
        (void)pgtable_unmap(&p->pt, va);
        freed_frames += span / PAGE_SIZE;
        *dropped += span / PAGE_SIZE;
        give_back_later(p, &waiting, phys, (uint32_t)(span / PAGE_SIZE)); /* not before the harts are told */
        va = (va & ~(virt_t)(span - 1u)) + span;
    }
    give_back_the_waiting(p, &waiting);
    return KERR_OK;
}

/* `munmap`: the pages **and** the record.
 *
 * **Nothing used to remove the record**, and the cost of that grew. While
 * mappings were backed eagerly it was an address-space leak: the range kept
 * its entry for ever, so the gap search never offered those addresses again
 * and a program that mapped and unmapped in a loop walked down the window
 * until `mmap` returned `ENOMEM` with the address space nearly empty.
 *
 * Demand paging made it worse than a leak. A fault inside a recorded region
 * is backed on the spot, so a read of memory the program had *returned*
 * found a region that still claimed it and was handed a fresh zero page —
 * a use-after-free that silently works, which is the opposite of what
 * unmapping is for. The record is the authority on what a process may
 * touch, so forgetting a range is not bookkeeping: it is the unmapping.
 *
 * The record goes first. It is the only step that can fail having changed
 * nothing (a partial unmap splits a region, and the split needs a slot), so
 * doing it first means a refusal leaves the mapping intact rather than
 * leaving pages freed under a record that still promises them. */
/* Whether a range would cut in half a region that has to stay whole: a
 * `MAP_HUGETLB` one, whose 2 MiB pages the program asked for and must keep
 * — unmapping a quarter of one is refused rather than splitting it into
 * the small pages it was asked not to be. A file-backed region may be cut:
 * each half takes its own reference to the file (`uspace_install_hooks`).
 * It used to be refused for want of that, and `mprotect` cut one anyway. */
static bool must_be_whole(struct uproc *p, virt_t at, uint64_t bytes) {
    const struct vma *r = vma_find(&p->vmas, at);
    if (r == NULL || (r->flags & VMA_HUGE) == 0) {
        return false;
    }
    return at != r->start || bytes != r->end - r->start;
}

int uspace_unmap(struct uproc *p, virt_t at, uint64_t bytes) {
    struct files_going going = {NULL};
    uint64_t pages = 0;
    int rc;
    if ((at & (PAGE_SIZE - 1u)) != 0 || !page_count(bytes, &pages)) {
        return KERR_INVAL;
    }
    if (must_be_whole(p, at, pages * PAGE_SIZE)) {
        return KERR_INVAL;
    }
    if (vma_remove(&p->vmas, at, at + pages * PAGE_SIZE, note_the_file, &going) != KERR_OK) {
        return KERR_NOMEM; /* nothing was changed, and nothing noted */
    }
    rc = drop_pages(p, at, bytes);
    let_the_files_go(&going); /* after the pages: a released object's frames must be mapped nowhere */
    return rc;
}

/* Pages given up because the program said it would not need them. */
static uint64_t discarded_pages;

uint64_t uspace_discarded_pages(void) {
    return discarded_pages;
}

/* Throws away the pages in a range, keeping the addresses.
 *
 * **`MADV_DONTNEED` is not advice, whatever its name suggests.** On Linux,
 * for private memory, it is a guarantee: the pages are gone and the next
 * read of those addresses returns **zero**. A runtime builds on that. Go's
 * allocator returns memory to the kernel this way and records that the
 * range is now zeroed, so when it hands the range out again it **skips
 * zeroing it** — there is nothing to zero, the kernel promised.
 *
 * This kernel accepted the call, answered 0 and kept the pages, with a
 * comment explaining that discarding was optional. That was the §0
 * corruption: the runtime handed a fresh allocation memory that still held
 * the previous owner's bytes, without zeroing it, because this kernel had
 * said it was zero. A program then read values it never wrote — most
 * visibly a brand-new `[]bool` that was already `true` everywhere, so a
 * sieve skipped its whole outer loop and summed nothing.
 *
 * The addresses stay mapped as far as the *record* is concerned: the region
 * is untouched and a later touch faults a fresh zero page in the ordinary
 * way. Only the pages go. A file-backed range re-reads its file on the next
 * fault, which is what Linux does and what `back_file_page` already
 * implements.
 *
 * A range that would split a huge mapping is left alone rather than
 * rounded: 2 MiB is one entry, and discarding all of it because a quarter
 * was named would throw away memory the program still wants. Advice may be
 * declined; a promise about *these* addresses may not be broken. */
int uspace_discard_range(struct uproc *p, virt_t at, uint64_t bytes) {
    uint64_t pages = 0;
    if (p == NULL || !p->built || (at & (PAGE_SIZE - 1u)) != 0 ||
        !page_count(bytes, &pages)) {
        return KERR_INVAL;
    }
    if (pages == 0) {
        return KERR_OK;
    }
    if (must_be_whole(p, at, pages * PAGE_SIZE)) {
        return KERR_OK; /* a huge mapping named in part: declined, not rounded */
    }
    for (virt_t va = at; va < at + pages * PAGE_SIZE; va += PAGE_SIZE) {
        phys_t phys = 0;
        uint64_t flags = 0, size = 0;
        if (pgtable_lookup(&p->pt, va, &phys, &flags, &size)) {
            discarded_pages++;
        }
    }
    return drop_pages(p, at, pages * PAGE_SIZE);
}

/* Sends one of a process's pages out to swap, if it finds one it may.
 *
 * **What it may not take** is the interesting half. A page that is part of
 * a huge mapping is one entry over 2 MiB and cannot be paged piecemeal; a
 * file-backed page should be dropped and re-read rather than written to
 * swap, which is cheaper and is not built yet; a `PROT_NONE` region has no
 * pages; and the trampoline the signal handlers return through must be
 * there at the moment a signal is delivered, which is exactly when the
 * kernel cannot wait for a disk. Everything else — anonymous memory, which
 * is nearly all of a program's — is fair.
 *
 * The frame is freed only after the removal has reached every hart, because
 * a hart still holding the old translation would write into a frame that
 * now belongs to something else. That is the same rule as `munmap`'s, and
 * the reason the order here is write, record, publish, free.
 *
 * Reports how many pages it managed, which is not always what was asked:
 * running out of slots is ordinary and is not an error. */
/* Whether a region's pages may be sent out at all. */
static bool may_page_out(const struct uproc *p, const struct vma *r) {
    /* The trampoline is excluded by **this process's** address for it: with
     * randomisation there is no single constant to compare against, and
     * comparing with the un-randomised one would have let the trampoline be
     * paged out — after which a returning signal handler faults on the one
     * page that must always be present. */
    return r->prot != 0 && r->file == NULL && (r->flags & VMA_HUGE) == 0 &&
           r->start != p->trampoline && r->start != vdso_at(p) && r->start != vdso_at(p) - PAGE_SIZE;
}

/* One page out, reporting whether it went. */
static bool page_out_one(struct uproc *p, virt_t va) {
    phys_t phys = 0;
    uint64_t flags = 0, span = 0;
    uint32_t slot = 0;
    /* **A megapage is split on its way out**, as Linux does: only the page
     * chosen goes to swap, and the other 511 stay where they are. */
    if (!pgtable_lookup(&p->pt, va, &phys, &flags, &span) ||
        (span != PAGE_SIZE && (split_huge(p, va) != KERR_OK ||
                               !pgtable_lookup(&p->pt, va, &phys, &flags, &span)))) {
        return false;
    }
    phys &= ~(phys_t)(PAGE_SIZE - 1u);
    if (swap_out(phys, &slot) != KERR_OK) {
        return false;
    }
    if (pgtable_set_swapped(&p->pt, va, slot) != KERR_OK) {
        swap_release(slot);
        return false;
    }
    /* **Published before the frame is freed**, because a hart still holding
     * the old translation would write into a frame that now belongs to
     * something else. The same rule as `munmap`'s, and the reason the order
     * is write, record, publish, free. */
    published_removal(p);
    mem_free_pages(phys, 1);
    pages_out_to_swap++;
    return true;
}

uint32_t uspace_reclaim_range(struct uproc *p, virt_t at, uint64_t pages) {
    uint32_t done = 0;
    if (p == NULL || !swap_enabled()) {
        return 0;
    }
    for (uint64_t i = 0; i < pages; i++) {
        virt_t va = at + i * PAGE_SIZE;
        const struct vma *r = vma_find(&p->vmas, va);
        if (r != NULL && may_page_out(p, r) && page_out_one(p, va)) {
            done++;
        }
    }
    return done;
}

/* Pages given a second chance because they had been accessed, and sweeps
 * that found nothing to take. Reported because the difference between "this
 * policy chose well" and "this policy is the old one wearing a hat" is
 * invisible from the page count alone. */
static uint64_t second_chances;
static uint64_t sweeps_empty;

void uspace_trace_faults(uint32_t n) {
    fault_trace = n;
}

uint64_t uspace_second_chances(void) {
    return second_chances;
}

/* One step of the clock: the next page at or after the cursor, wrapping.
 *
 * The cursor is a virtual address rather than an index, because regions are
 * added and removed between sweeps and an index would point at a different
 * region each time — which is how a "rotating" policy quietly becomes a
 * fixed one. */
static bool next_candidate(struct uproc *p, virt_t from, virt_t *va, bool *wrapped) {
    virt_t best = 0;
    bool found = false;
    for (uint32_t i = 0; i < p->vmas.n; i++) {
        const struct vma *r = &p->vmas.v[i];
        virt_t at;
        if (!may_page_out(p, r)) {
            continue;
        }
        at = r->start > from ? r->start : from;
        if (at >= r->end) {
            continue;
        }
        if (!found || at < best) {
            best = at;
            found = true;
        }
    }
    if (found) {
        *va = best;
        return true;
    }
    /* Nothing at or after the cursor: start again from the bottom, once. */
    if (*wrapped || from == 0) {
        return false;
    }
    *wrapped = true;
    return next_candidate(p, 0, va, wrapped);
}

/* Sends up to `want` of a process's pages out to swap, reporting how many
 * went. Anonymous pages only: a huge mapping is one entry over 2 MiB, a
 * file-backed page is better dropped and re-read, and the signal
 * trampoline has to be there at the moment a signal is delivered — which
 * is precisely when the kernel cannot wait for a disk. */
static uint32_t uspace_reclaim_pages(struct uproc *p, uint32_t want) {
    uint32_t done = 0;
    uint64_t looked = 0;
    bool wrapped = false;
    bool cleared_any = false;
    if (p == NULL || !swap_enabled()) {
        return 0;
    }
    /* **A clock, not a scan from the beginning.** The old policy took the
     * first page of the first region every time, which on a program with a
     * hot heap at the bottom of its address space is the worst possible
     * choice: it evicts what is being used and leaves what is not.
     *
     * This asks the hardware instead. `PTE_A` is set when a page is
     * touched, so a page whose bit is clear has not been used since the
     * sweep that cleared it: that is the page to take. A page whose bit is
     * set gets it **cleared** and is left alone — a second chance — and the
     * cursor moves on. Over successive sweeps the cursor rotates and the
     * pages that keep coming back with the bit clear are the cold ones.
     *
     * The bound is two passes' worth of pages: the first may do nothing but
     * clear bits, which is the price of learning what is cold, and a third
     * pass would mean evicting pages the second pass had just given a
     * chance to. */
    while (done < want && looked < 2u * (uint64_t)want + 64u) {
        virt_t va = 0;
        if (!next_candidate(p, p->reclaim_cursor, &va, &wrapped)) {
            break;
        }
        p->reclaim_cursor = va + PAGE_SIZE;
        looked++;
        if (pgtable_clear_accessed(&p->pt, va)) {
            second_chances++;
            cleared_any = true;
            continue;
        }
        done += page_out_one(p, va) ? 1u : 0u;
    }
    /* **The flush that makes the next sweep honest.** A hart holding a
     * translation whose `A` was already set never writes the table again,
     * so a bit cleared above would stay clear however hard the page is
     * used — and the next sweep would evict the busiest page on the
     * machine. One fence per sweep rather than one per page: the cost is
     * paid once for the information the whole sweep gathered. */
    if (cleared_any) {
        published_removal(p);
    }
    sweeps_empty += done == 0 ? 1u : 0u;
    return done;
}

/* ── mremap ────────────────────────────────────────────────────────────── */

/* How many pages `mremap` has re-pointed rather than copied. */
static uint64_t moved_pages;

uint64_t uspace_moved_pages(void) {
    return moved_pages;
}

/* Times a page was found mapped at an address the region record called
 * free. Always a bug, in whatever put it there. */
static uint32_t stale_records;

uint32_t uspace_stale_records(void) {
    return stale_records;
}

/* The one region the old range lies inside, or NULL.
 *
 * Linux's rule, and it is not a formality: a range spanning two regions has
 * two sets of rights, and moving it would have to invent one for the
 * result. The caller is told `EFAULT`, which is also the answer for a range
 * that is not mapped at all — including one a program has already unmapped,
 * now that `munmap` forgets it. */
static const struct vma *whole_region(struct uproc *p, virt_t at, uint64_t bytes) {
    const struct vma *r = vma_find(&p->vmas, at);
    if (r == NULL || bytes > r->end - at) {
        return NULL;
    }
    return r;
}

/* Re-points one page's frame at a new address, or does nothing when there is
 * no frame there.
 *
 * **The flags come from the old entry, not from the region's rights.** A
 * page can carry less than its region allows — a copy-on-write page is left
 * read-only with `PTE_COW` set, so a child's and a parent's next store each
 * fault — and recomputing the flags from `prot` would hand it back writable,
 * which is two processes sharing a page each believes it owns. That is the
 * kind of corruption this kernel has already paid for once.
 *
 * An absent page stays absent, and that is not a shortcut: with demand
 * paging a mapping is mostly holes, and faulting them in to move them would
 * make a move cost what the mapping would have cost eagerly. */
static int move_one_frame(struct uproc *p, virt_t from, virt_t to) {
    phys_t phys = 0;
    uint64_t flags = 0, size = 0;
    int rc;
    if (!pgtable_lookup(&p->pt, from, &phys, &flags, &size)) {
        return KERR_OK;
    }
    if (size != PAGE_SIZE) {
        /* A transparent megapage moves as its 512 pages: the destination
         * is not necessarily 2 MiB aligned. */
        rc = split_huge(p, from);
        if (rc != KERR_OK || !pgtable_lookup(&p->pt, from, &phys, &flags, &size)) {
            return rc != KERR_OK ? rc : KERR_IO;
        }
    }
    rc = pgtable_map(&p->pt, to, phys, PAGE_SIZE, flags);
    if (rc != KERR_OK) {
        return rc;
    }
    (void)pgtable_unmap(&p->pt, from);
    moved_pages++;
    return KERR_OK;
}

/* Moves a whole range's frames, all or nothing.
 *
 * Nothing is copied, which is the entire reason `mremap` exists: growing a
 * 64 MiB arena costs the page-table entries for the pages that have been
 * touched and not one byte of memcpy.
 *
 * Only the table levels can run out, and part-way through is the one state
 * a caller cannot be told about — so what moved moves back, and the refusal
 * leaves the mapping exactly where it was. Putting it back cannot fail in
 * turn: unmapping leaves the intermediate tables behind, so the addresses
 * being restored still have theirs. */
static int move_frames(struct uproc *p, virt_t from, virt_t to, uint64_t pages) {
    uint64_t before = moved_pages;
    int rc = KERR_OK;
    for (uint64_t i = 0; i < pages; i++) {
        rc = move_one_frame(p, from + i * PAGE_SIZE, to + i * PAGE_SIZE);
        if (rc == KERR_OK) {
            continue;
        }
        while (i-- > 0) {
            (void)move_one_frame(p, to + i * PAGE_SIZE, from + i * PAGE_SIZE);
        }
        moved_pages = before; /* a move and its undoing are not two moves */
        return rc;
    }
    return rc;
}

/* Grows a mapping where it stands, by recording the pages past its end.
 *
 * Inserting the tail **is** the test of whether the space is free:
 * `vma_insert` refuses a range that overlaps a region, and one that is
 * adjacent with the same rights is merged into the region it extends. So
 * the whole operation is a record change — demand paging means the new
 * pages cost nothing until they are touched, which is what makes growing in
 * place the cheap case rather than merely the convenient one. */
/* What a remapped range is: its rights, and for a shared mapping of a file
 * (a memfd, an area, a device's frames) the file, where in it the range
 * begins, and the region's flags. Anonymous: file NULL. */
struct remap_backing {
    uint32_t prot, flags;
    struct file *file;
    uint64_t offset;
};

/* [start, end) recorded as `b` describes, `skip` bytes into it: a file's
 * region takes a reference of its own, given back if the record is refused. */
static int record_like(struct uproc *p, virt_t start, virt_t end, const struct remap_backing *b, uint64_t skip) {
    int rc;
    if (b->file == NULL) {
        return vma_insert(&p->vmas, start, end, b->prot, 0);
    }
    (void)file_get(b->file);
    rc = vma_insert_backed(&p->vmas, start, end, b->prot, b->flags, b->file, b->offset + skip);
    if (rc != KERR_OK) {
        file_put(b->file);
    }
    return rc;
}

/* Whether a file's mapping may reach `bytes` from where it begins: the file
 * answers for its last page, as `mmap` asks of a device's frames. */
static bool file_reaches(const struct remap_backing *b, uint64_t bytes) {
    phys_t last = 0;
    return b->file == NULL ||
           (b->file->ops->map_page != NULL &&
            b->file->ops->map_page(b->file, b->offset + bytes - PAGE_SIZE, &last) == KERR_OK);
}

static int grow_in_place(struct uproc *p, virt_t at, uint64_t old_bytes, uint64_t new_bytes,
                         const struct remap_backing *b) {
    const struct vma *region = vma_find(&p->vmas, at);
    if (new_bytes > p->stack_top - at) {
        return KERR_NOMEM;
    }
    if (b->file == NULL) {
        return record_like(p, at + old_bytes, at + new_bytes, b, old_bytes);
    }
    /* A file's mapping grows as the one region it is, so it can be resized
     * again (libwayland grows a pool several times). Only its end can grow. */
    return region != NULL && region->end == at + old_bytes ? vma_grow(&p->vmas, at, at + new_bytes) : KERR_NOMEM;
}

/* Moves a mapping somewhere it fits.
 *
 * The destination is recorded **first**, because that is the only step that
 * can fail without having changed anything — and recording it is also what
 * makes the destination unavailable to anything else that looks for a gap.
 * A caller-chosen destination that overlaps the source is refused by the
 * insert itself, which is `EINVAL` and the right answer. */
/* The records of a range whose pages have moved away or never came, and
 * the files they held. */
static void forget_regions(struct uproc *p, virt_t at, uint64_t bytes) {
    struct files_going going = {NULL};
    (void)vma_remove(&p->vmas, at, at + bytes, note_the_file, &going);
    let_the_files_go(&going);
}

static int move_mapping(struct uproc *p, virt_t at, uint64_t old_bytes, uint64_t new_bytes,
                        const struct remap_backing *b, virt_t to, virt_t *out) {
    virt_t base = to != 0 ? to : place_mapping(p, 0, new_bytes / PAGE_SIZE, 0u);
    int rc;
    if (base == 0) {
        return KERR_NOMEM; /* no gap in the window is large enough */
    }
    /* A caller-chosen destination has to be inside the window `mmap` places
     * into. Below it lie the program's text and its break, and the break is
     * **not** in the region record — so an overlap there is one `vma_insert`
     * cannot see, and the move would map over live memory. */
    if (base < p->mmap_floor || base >= p->stack_top || new_bytes > p->stack_top - base) {
        return KERR_INVAL;
    }
    rc = record_like(p, base, base + new_bytes, b, 0);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = move_frames(p, at, base, old_bytes / PAGE_SIZE);
    if (rc != KERR_OK) {
        forget_regions(p, base, new_bytes);
        /* **The destination was already mapped**, at an address the record
         * said was free. That is not a reason to refuse a move; it is the
         * record and the page tables disagreeing, and the move is the only
         * thing in a position to notice. Counted rather than flattened into
         * the caller's `ENOMEM`, because it is the symptom of a mapping that
         * nothing recorded — which is how this kernel's worst class of bug
         * presents, and it was this very path that found the last one. */
        if (rc == KERR_EXIST) {
            stale_records++;
            rc = KERR_NOMEM; /* what `mremap` is allowed to say */
        }
        return rc;
    }
    forget_regions(p, at, old_bytes);
    published_removal(p); /* the old addresses no longer translate anywhere */
    *out = base;
    return KERR_OK;
}

/* The region's backing, read out of it (the next insert or remove invalidates
 * the pointer): KERR_INVAL for what is not resized here. A huge region would
 * have to split or extend a 2 MiB page; a private mapping of a file would have
 * to decide what its new part reads, and `mremap` is not told. A shared one's
 * new part is simply more of the same file. */
static int backing_of(const struct vma *region, virt_t at, struct remap_backing *b) {
    if ((region->flags & VMA_HUGE) != 0 || (region->file != NULL && (region->flags & VMA_SHARED) == 0)) {
        return KERR_INVAL;
    }
    b->prot = region->prot, b->flags = region->flags;
    b->file = region->file;
    b->offset = region->file != NULL ? region->offset + (at - region->start) : 0;
    return KERR_OK;
}

int uspace_remap(struct uproc *p, virt_t at, uint64_t old_bytes, uint64_t new_bytes, bool may_move,
                 virt_t to, virt_t *out) {
    uint64_t old_pages = 0, new_pages = 0;
    const struct vma *region;
    struct remap_backing b;
    if (p == NULL || out == NULL || (at & (PAGE_SIZE - 1u)) != 0 || (to & (PAGE_SIZE - 1u)) != 0) {
        return KERR_INVAL;
    }
    if (!page_count(old_bytes, &old_pages) || !page_count(new_bytes, &new_pages)) {
        return KERR_INVAL;
    }
    old_bytes = old_pages * PAGE_SIZE;
    new_bytes = new_pages * PAGE_SIZE;
    region = whole_region(p, at, old_bytes);
    if (region == NULL) {
        return KERR_FAULT;
    }
    if (backing_of(region, at, &b) != KERR_OK || !file_reaches(&b, new_bytes)) {
        return KERR_INVAL;
    }
    *out = at;
    if (new_bytes < old_bytes) {
        return uspace_unmap(p, at + new_bytes, old_bytes - new_bytes);
    }
    if (to == 0 && new_bytes == old_bytes) {
        return KERR_OK;
    }
    if (to == 0 && grow_in_place(p, at, old_bytes, new_bytes, &b) == KERR_OK) {
        published_addition();
        return KERR_OK;
    }
    if (!may_move) {
        return KERR_NOMEM;
    }
    return move_mapping(p, at, old_bytes, new_bytes, &b, to, out);
}

/* Whether `va` lies in a `MAP_SHARED` device region. */
static bool in_shared_region(struct uproc *p, virt_t va) {
    const struct vma *r = vma_find(&p->vmas, va);
    return r != NULL && (r->flags & VMA_SHARED) != 0;
}

void *uspace_shared_file_at(virt_t va, virt_t *end) {
    const struct vma *r = vma_find(&uspace_current()->vmas, va);
    if (r == NULL) {
        return NULL;
    }
    *end = r->end;
    return (r->flags & VMA_SHARED) != 0 ? r->file : NULL;
}

bool uspace_is_mapped_at(virt_t va) {
    return vma_find(&uspace_current()->vmas, va) != NULL;
}

/* Pages `mprotect` made writable that were still another process's too, and
 * so were given copy-on-write rather than write. */
static uint32_t protect_kept_cow;

uint32_t uspace_protect_kept_cow(void) {
    return protect_kept_cow;
}

/* Whether `mprotect` keeps a still-shared private page copy-on-write. On by
 * default; `minikern.protectshares` turns it off — the old behaviour, kept
 * as the control that proves the fix is what makes the test pass. */
static bool protect_keeps_cow = true;

void uspace_set_protect_keeps_cow(bool on) {
    protect_keeps_cow = on;
}

/* The page-table bits for a page whose rights become `prot`.
 *
 * **A private page whose frame another process still holds is never made
 * writable.** `fork` shares every page copy-on-write; re-mapping one with
 * the plain write bit — what this did — gave both processes one writable
 * frame, so each saw the other's stores. It is made copy-on-write instead,
 * and the first store copies it. A shared device region is the exception:
 * its frames are meant to be written by everyone that maps them. */
static uint64_t protected_bits(struct uproc *p, virt_t va, phys_t phys, uint32_t prot) {
    uint64_t bits = prot_bits(prot);
    if (protect_keeps_cow && (bits & PTE_W) != 0 && !in_shared_region(p, va) &&
        mem_page_shares(phys & ~(phys_t)(PAGE_SIZE - 1u)) > 1u) {
        protect_kept_cow++;
        bits = (bits & ~(uint64_t)PTE_W) | PTE_COW;
    }
    return bits;
}

/* One 4 KiB page's new rights — or, for a megapage the range covered whole
 * (`protect_megapages` left it), nothing: it was done there. */
static int protect_one(struct uproc *p, virt_t va, uint32_t prot) {
    phys_t phys = 0;
    uint64_t flags = 0, size = 0;
    /* Absent: never touched, or out in swap. Either way the fault that
     * brings it in reads the region's new rights. Backing it here put a zero
     * page over a swapped page's slot, or in place of a file's contents. */
    if (!pgtable_lookup(&p->pt, va, &phys, &flags, &size) || size != PAGE_SIZE) {
        return KERR_OK;
    }
    (void)pgtable_unmap(&p->pt, va);
    return pgtable_map(&p->pt, va, phys, PAGE_SIZE, protected_bits(p, va, phys, prot));
}

/* The megapages in [at, end), before the page-by-page pass.
 *
 * One covered whole keeps its 2 MiB and takes the new rights. One covered in part is split, so the pass below changes
 * only what was named — except in a `MAP_HUGETLB` region, which Linux too
 * only protects in whole pages: `EINVAL` there. Re-mapping 4 KiB over a
 * megapage, as this did, dropped the other 511 pages' contents. */
static int protect_megapages(struct uproc *p, virt_t at, virt_t end, uint32_t prot) {
    int rc = KERR_OK;
    for (virt_t va = at & ~(virt_t)(MEGAPAGE_SIZE - 1u); rc == KERR_OK && va < end;
         va += MEGAPAGE_SIZE) {
        phys_t phys = 0;
        uint64_t flags = 0, size = 0;
        const struct vma *r = vma_find(&p->vmas, va > at ? va : at);
        if (!pgtable_lookup(&p->pt, va > at ? va : at, &phys, &flags, &size) ||
            size != MEGAPAGE_SIZE) {
            continue;
        }
        if (va < at || va + MEGAPAGE_SIZE > end) {
            rc = r != NULL && (r->flags & VMA_HUGE) != 0 ? KERR_INVAL : split_huge(p, at > va ? at : va);
        } else {
            (void)pgtable_unmap(&p->pt, va);
            rc = pgtable_map(&p->pt, va, phys & ~(phys_t)(MEGAPAGE_SIZE - 1u), MEGAPAGE_SIZE,
                             prot_bits(prot));
        }
    }
    return rc;
}

/* Whether `mprotect` would make writable a shared region of a device opened
 * read-only, or a read-only file's shared view (VMA_NOWRITE) — Linux's
 * `EACCES`: the descriptor's mode bounds every mapping made from it, for as
 * long as the mapping lives. */
static bool write_beyond_the_open(struct uproc *p, virt_t at, virt_t end, uint32_t prot) {
    if ((prot & PROT_WRITE) == 0) {
        return false;
    }
    for (uint32_t i = 0; i < p->vmas.n; i++) {
        const struct vma *r = &p->vmas.v[i];
        if (r->end > at && r->start < end &&
            ((r->flags & VMA_NOWRITE) != 0 ||
             ((r->flags & VMA_SHARED) != 0 && (((struct file *)r->file)->flags & O_ACCMODE) == O_RDONLY))) {
            return true;
        }
    }
    return false;
}

/* Whether every page of [at, end) is something the process has: in a
 * region, or mapped by the loader, which records no region. */
static bool all_is_mapped(struct uproc *p, virt_t at, virt_t end, bool *all_recorded) {
    *all_recorded = true;
    for (virt_t va = at; va < end; va += PAGE_SIZE) {
        if (vma_find(&p->vmas, va) == NULL) {
            *all_recorded = false;
            if (pgtable_empty_span(&p->pt, va) != 0) {
                return false;
            }
        }
    }
    return true;
}

/* Records a range's new rights: the record is what answers a fault, so it
 * changes with the pages. KERR_NOMEM when part of the range is not mapped
 * at all (Linux's answer) or the record has no room to split. */
static int record_rights(struct uproc *p, virt_t at, virt_t end, uint32_t prot) {
    bool all_recorded = false;
    int rc = vma_protect(&p->vmas, at, end, prot);
    if (rc != KERR_NOMEM) {
        return rc;
    }
    return all_is_mapped(p, at, end, &all_recorded) && !all_recorded ? KERR_OK : KERR_NOMEM;
}

/* Every page there is in [at, end), stepping over what is empty. */
static int protect_pages(struct uproc *p, virt_t at, virt_t end, uint32_t prot) {
    int rc = KERR_OK;
    while (rc == KERR_OK && at < end) {
        uint64_t empty = pgtable_empty_span(&p->pt, at);
        rc = empty != 0 ? KERR_OK : protect_one(p, at, prot);
        at += empty != 0 ? empty : PAGE_SIZE;
    }
    return rc;
}

int uspace_protect(struct uproc *p, virt_t at, uint64_t bytes, uint32_t prot) {
    uint64_t pages = 0;
    virt_t end;
    int rc;
    if ((at & (PAGE_SIZE - 1u)) != 0) {
        return KERR_INVAL;
    }
    if (bytes == 0) {
        return KERR_OK;
    }
    if (!page_count(bytes, &pages) || at >= USER_TOP || pages * PAGE_SIZE > USER_TOP - at) {
        return KERR_NOMEM;
    }
    end = at + pages * PAGE_SIZE;
    if (write_beyond_the_open(p, at, end, prot)) {
        return KERR_ACCES;
    }
    rc = record_rights(p, at, end, prot);
    rc = rc != KERR_OK ? rc : protect_megapages(p, at, end, prot);
    rc = rc != KERR_OK ? rc : protect_pages(p, at, end, prot);
    /* `mprotect` both adds and takes away, and which one it did is not
     * tracked here — so it takes the safe side. */
    published_removal(p);
    if ((prot & PROT_EXEC) != 0) {
        mmu_sync_code_everywhere(); /* it may have been written as data until now */
    }
    return rc;
}

virt_t uspace_brk(struct uproc *p, virt_t want) {
    virt_t from = (p->brk + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    virt_t to = (want + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    if (want == 0 || want < p->brk_floor || want >= p->mmap_floor ||
        (from < to && !vma_range_free(&p->vmas, from, to))) {
        return p->brk; /* out of its range, or into something mapped in the way */
    }
    for (virt_t va = from; va < to; va += PAGE_SIZE) {
        if (back_one_page(p, va, PROT_READ | PROT_WRITE) != KERR_OK) {
            return p->brk; /* refused, and the break has not moved */
        }
    }
    if (to < from) {
        (void)drop_pages(p, to, from - to);
    }
    p->brk = want;
    /* The break only ever grows here (a shrink unmaps, and that path
     * broadcasts for itself), so this hart is enough. */
    published_addition();
    return p->brk;
}

uint32_t uspace_current_umask(void) {
    const struct uproc *me = uspace_current();
    return me == NULL ? FIRST_UMASK : me->umask; /* the kernel's own files too */
}

const char *uspace_current_cwd(void) {
    const struct uproc *me = uspace_current();
    /* **"/" rather than an empty string** when there is no process: the
     * boot path resolves paths too, and a caller that had to distinguish
     * "no process" from "the root" would get it wrong somewhere. */
    return me == NULL || me->cwd[0] == '\0' ? "/" : me->cwd;
}

int uspace_set_cwd(const char *path) {
    struct uproc *me = uspace_current();
    uint32_t n = 0;
    if (me == NULL) {
        return KERR_SRCH;
    }
    if (path == NULL || path[0] != '/') {
        return KERR_INVAL; /* stored absolute, so every resolution is cheap */
    }
    while (path[n] != '\0') {
        if (n + 1u >= sizeof me->cwd) {
            return KERR_NAMETOOLONG;
        }
        me->cwd[n] = path[n];
        n++;
    }
    /* **The trailing slash is dropped except at the root**, so that joining
     * never produces "//x" — which this kernel's path comparison treats as a
     * different path from "/x" and would make a `chdir("/")` followed by an
     * open fail for a reason nobody could see. */
    while (n > 1u && me->cwd[n - 1u] == '/') {
        n--;
    }
    me->cwd[n] = '\0';
    return KERR_OK;
}
