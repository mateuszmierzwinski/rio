#include "kernel/mem.h"

#include "arch/riscv/mmu.h"

#include <stddef.h>

#include "arch/riscv/pgtable.h"
#include "arch/riscv/spinlock.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/kheap.h"
#include "core/pmm.h"


/* The bitmap lives in the kernel's .bss rather than in the memory it
 * describes, which keeps the bootstrap honest: there is no moment where the
 * allocator is allocating the storage it needs to exist.
 *
 * 8 GiB of 4 KiB frames is 2 Mi frames, which is 256 KiB of bitmap. That is
 * sized for the largest VisionFive 2 so the same image runs on every one of
 * them; a board with less simply uses less of it. */
#define MAX_RAM_BYTES (8ull * 1024 * 1024 * 1024)
#define MAX_FRAMES (MAX_RAM_BYTES / PMM_PAGE_SIZE)

/* One share count per frame; see `pmm_set_refcounts`. At a byte each this
 * is 2 MiB for the 8 GiB a board can carry, which is the price of being able
 * to share a page at all. */
static uint8_t frame_refs[MAX_FRAMES];

static uint32_t frame_bits[PMM_BITMAP_WORDS(MAX_FRAMES)];
static struct pmm frames;
static struct kheap heap;
static uint32_t total_pages;

/* The heap asks for pages through a port, so it has no idea what is under
 * it — which is what let it be host-tested before any of this existed. */
/* Whether a frame is ever handed out a second time.
 *
 * **A diagnostic that splits the §0 hunt in half.** The corruption looks
 * like a page with two owners, and the two ways that can happen are a frame
 * mapped at two addresses — which an audit of the whole address space says
 * never happens — and a frame serving two *purposes*: a user page that is
 * also a thread's kernel stack, a page table, or a block of the kernel
 * heap. The second kind is invisible to that audit, because the kernel
 * reaches its own memory through the identity map and not through a user
 * entry.
 *
 * Both require **reuse**. With this on, nothing is ever reused: a free is a
 * leak. If the corruption survives that, no frame ever serves two purposes
 * and the whole aliasing family is wrong. 2 GiB is far more than this
 * reproducer allocates, so leaking everything costs nothing but honesty. */
static bool never_reuse;

void mem_never_reuse(bool on) {
    never_reuse = on;
}

/* Pages the kernel heap has taken from the frame allocator and given back.
 *
 * **The frames the heap gives back go to user pages**, which makes the heap
 * a second owner of the same pool: a page freed while something still holds
 * a pointer into it comes back as somebody's fresh anonymous memory, full
 * of whatever the kernel last wrote there. The user-side counter
 * (`uspace_freed_frames`) says "no frames freed" and means only "no
 * *mappings* went away", which is how this side stayed invisible. */
static uint64_t heap_pages_taken;
static uint64_t heap_pages_given_back;

void mem_heap_traffic(uint64_t *taken, uint64_t *given_back) {
    *taken = heap_pages_taken;
    *given_back = heap_pages_given_back;
}

static unsigned long enter_the_allocator(void);
static void leave_the_allocator(unsigned long was);

static int heap_alloc_page(void *self, uint32_t npages, void **virt) {
    phys_t phys = 0;
    unsigned long was;
    int rc;
    (void)self;
    was = enter_the_allocator();
    rc = pmm_alloc(&frames, npages, 1, &phys);
    leave_the_allocator(was);
    if (rc != KERR_OK) {
        return rc;
    }
    heap_pages_taken += npages;
    /* **The direct map, which is the addition that comment predicted.** It
     * was not quite "the only line": the drivers that hand memory to
     * hardware had the same assumption baked in, each in its own way, and
     * the compiler could not see any of them because an identity map makes
     * a physical address and a pointer the same number. */
    *virt = mmu_phys_to_virt(phys);
    return KERR_OK;
}

static bool heap_keeps_its_pages;

void mem_heap_keep_pages(bool on) {
    heap_keeps_its_pages = on;
}

static bool frees_kept_frames(phys_t phys, uint32_t npages, const void *caller);

static void heap_free_page(void *self, void *virt, uint32_t npages) {
    (void)self;
    heap_pages_given_back += npages;
    if (heap_keeps_its_pages || never_reuse) {
        /* Leaked on purpose: a page the heap never gives back cannot be
         * handed to a user mapping, so if the corruption stops when this is
         * on, what reaches user memory is a write through a pointer into
         * freed *kernel* memory. 1.5 MiB on a 2 GiB machine is a cheap
         * answer to that question. */
        return;
    }
    if (frees_kept_frames(mmu_virt_to_phys(virt), npages, __builtin_return_address(0))) {
        return;
    }
    {
        unsigned long was = enter_the_allocator();
        (void)pmm_free(&frames, mmu_virt_to_phys(virt), npages);
        leave_the_allocator(was);
    }
}

/* What must never be handed out.
 *
 * **Everything below the kernel's load address belongs to the firmware.**
 * OpenSBI loads itself at the base of RAM and the kernel 2 MiB above it, so
 * that gap is the firmware's text, data and stacks — and it is still running:
 * every SBI call this kernel makes, including the one that prints, executes
 * there. Handing those frames out meant the virtio driver's queue landed on
 * top of the firmware, and the store was refused by the physical memory
 * protection OpenSBI sets up to defend itself. That refusal is luck: on a
 * machine with no such protection the write would have landed, and the
 * machine would have failed later, somewhere else, for no visible reason.
 *
 * The rule is therefore positional and needs no agreement with the
 * firmware: the kernel knows where it was loaded, and anything in RAM below
 * that was put there by whoever loaded it.
 *
 * Also reserved: the kernel image itself, the page-table arena, and the
 * device tree the firmware left in RAM — the command line still points into
 * it. **Where it is, not where one might expect it** (2026-12-19): the frames
 * above the arena were kept in its place, so a program that used nearly all
 * memory was given the tree, and `minikern.halt` was no longer there to read. */
/* **What may never be freed**: RAM's base up to the end of the kernel image
 * (firmware, then the image), the page-table arena and the device tree. `pmm_free` cannot
 * tell a reserved frame from an allocated one — both are "used" — so a free
 * that reaches one silently hands the firmware's memory to the next
 * allocation; the zero-ahead hart then wrote OpenSBI's PMP-protected frames
 * and the board froze (2026-12-15). Refused here, and the caller named. */
static phys_t kept_lo, kept_hi, arena_lo, arena_hi, tree_lo, tree_hi;
static uint32_t refused_frees;

static bool overlaps(phys_t a, uint64_t bytes, phys_t lo, phys_t hi) {
    return a < hi && a + bytes > lo;
}

bool mem_range_is_kept(phys_t phys, uint64_t bytes) {
    return overlaps(phys, bytes, kept_lo, kept_hi) || overlaps(phys, bytes, arena_lo, arena_hi) ||
           overlaps(phys, bytes, tree_lo, tree_hi);
}

/* Whether freeing `npages` at `phys` would release a kept frame: refused,
 * counted, and the first few reported with the caller's return address. */
static bool frees_kept_frames(phys_t phys, uint32_t npages, const void *caller) {
    uint64_t bytes = (uint64_t)npages * PMM_PAGE_SIZE;
    if (!mem_range_is_kept(phys, bytes)) {
        return false;
    }
    if (refused_frees++ < 4u) {
        kprintf("mem: REFUSED a free of %u page(s) at %llx (firmware/kernel/arena/tree), from %p\n",
                npages, (unsigned long long)phys, caller);
    }
    return true;
}

static void reserve_what_is_in_use(const struct bootinfo *info, phys_t arena_base,
                                   uint64_t arena_bytes) {
    /* **The physical bounds, asked for rather than taken from the linker
     * symbols.** Those read as the load address while the kernel executes
     * there and as its own high address afterwards — and this runs
     * afterwards. Reserving the high range left every physical page looking
     * taken: "0 of 2097152 pages free", on a machine with eight gigabytes.
     *
     * That the first symptom was total rather than partial was luck. A
     * reservation that had merely been the wrong *size* would have handed
     * the kernel's own pages to a process. */
    phys_t kernel_lo = 0;
    uint64_t kernel_bytes = 0;
    phys_t kernel_hi;
    mmu_kernel_phys_range(&kernel_lo, &kernel_bytes);
    kernel_hi = kernel_lo + kernel_bytes;
    if (info->mem_base < kernel_lo) {
        pmm_reserve(&frames, info->mem_base, kernel_lo - info->mem_base);
    }
    pmm_reserve(&frames, kernel_lo, kernel_hi - kernel_lo);
    pmm_reserve(&frames, arena_base, arena_bytes);
    kept_lo = info->mem_base < kernel_lo ? info->mem_base : kernel_lo;
    kept_hi = kernel_hi;
    arena_lo = arena_base;
    arena_hi = arena_base + arena_bytes;
    if (info->blob != NULL) {
        tree_lo = mmu_virt_to_phys(info->blob);
        tree_hi = tree_lo + info->block_size;
        pmm_reserve(&frames, tree_lo, info->block_size);
    }
}

int mem_init(const struct bootinfo *info, phys_t arena_base, uint64_t arena_bytes) {
    uint64_t pages = info->mem_size / PMM_PAGE_SIZE;
    if (pages == 0) {
        return KERR_INVAL;
    }
    if (pages > MAX_FRAMES) {
        kprintf("mem: %llu MiB is more than this build tracks; using %llu MiB\n",
                (unsigned long long)(info->mem_size / (1024u * 1024u)),
                (unsigned long long)(MAX_RAM_BYTES / (1024u * 1024u)));
        pages = MAX_FRAMES;
    }
    total_pages = (uint32_t)pages;
    pmm_init(&frames, info->mem_base, total_pages, frame_bits);
    /* **Somewhere to count shares**, before any frame is handed out.
     *
     * A frame that two address spaces hold — because `fork` gave them the
     * same page to copy on write, or because they asked for shared memory —
     * must not be freed when the first lets go. One byte per frame buys
     * that, and it has to exist before the first allocation or the counts
     * start out wrong. */
    pmm_set_refcounts(&frames, frame_refs);
    pmm_release(&frames, info->mem_base, (uint64_t)total_pages * PMM_PAGE_SIZE);
    reserve_what_is_in_use(info, arena_base, arena_bytes);
    kheap_init(&heap, &(struct page_port){.alloc = heap_alloc_page, .free = heap_free_page});
    return KERR_OK;
}

void mem_reserve_range(phys_t base, uint64_t bytes) {
    if (bytes == 0) {
        return;
    }
    pmm_reserve(&frames, base, bytes);
}

phys_t mem_base_address(void) {
    return frames.base;
}

const struct pmm *mem_frames(void) {
    return &frames;
}

/* **The frame allocator's own lock** (plan K4.3, step 4a).
 *
 * The allocator's bitmap and its share counts are read-modify-writes on
 * shared words. Until now what kept two harts out of them was the kernel
 * lock, and a flag here only *counted* a second hart that got in. A page
 * fault is to be taken without the kernel lock (step 4b), so the allocator
 * keeps harts apart itself: a spinning lock, held for the few dozen
 * instructions of one allocation, one free or one change of a share count,
 * with interrupts off for that time (an interrupt's handler on the same
 * hart may allocate, and would wait for its own hart for ever).
 *
 * In the order of locks it is inside the kernel lock and an address
 * space's, and outside the scheduler's: nothing is called with it held.
 *
 * The flag stays, inside the lock, as the check that the lock works:
 * `mem_allocator_collisions` must read 0 for ever now. */
static struct spinlock allocator_lock = SPINLOCK_INIT;
static uint32_t inside_the_allocator;
static uint32_t allocator_collisions;
static uint64_t allocator_takes, allocator_waits;

#define SSTATUS_SIE 2ul

uint32_t mem_allocator_collisions(void) {
    return allocator_collisions;
}

void mem_allocator_lock_counts(uint64_t *takes, uint64_t *waits) {
    *takes = allocator_takes;
    *waits = allocator_waits;
}

/* The allocator taken: this hart's interrupts off, then the lock. What is returned goes to `leave_the_allocator`. */
static unsigned long enter_the_allocator(void) {
    unsigned long was;
    uint64_t waited = 0;
    __asm__ volatile("csrrci %0, sstatus, 2" : "=r"(was));
    spin_lock_counting(&allocator_lock, &waited);
    allocator_takes++;
    allocator_waits += waited != 0 ? 1u : 0u;
    if (__atomic_exchange_n(&inside_the_allocator, 1u, __ATOMIC_ACQ_REL) != 0u) {
        allocator_collisions++;
    }
    return was;
}

static void leave_the_allocator(unsigned long was) {
    __atomic_store_n(&inside_the_allocator, 0u, __ATOMIC_RELEASE);
    spin_unlock(&allocator_lock);
    if ((was & SSTATUS_SIE) != 0ul) {
        __asm__ volatile("csrsi sstatus, 2");
    }
}

int mem_alloc_pages(uint32_t npages, uint32_t align_pages, phys_t *phys) {
    unsigned long was = enter_the_allocator();
    int rc = pmm_alloc(&frames, npages, align_pages, phys);
    leave_the_allocator(was);
    return rc;
}

/* **The kernel's reserve**: frames a user page may never take, 1/64 of RAM
 * capped at 64 MiB (16,384 pages on the 8 GiB board). A process that fills
 * memory gets its fault — `oomgo` dies with one — while the kernel still has
 * frames for page tables, stacks and its heap: with no reserve, exhaustion
 * during load left a kernel path that could not allocate holding the lock for
 * good (ROADMAP §0, 2026-12-15). */
static uint32_t user_reserve_pages(void) {
    uint32_t r = total_pages / 64u;
    return r > 16384u ? 16384u : r;
}

/* Asked of the shrinker beyond what one allocation needs (16 MiB), so that a
 * program filling memory does not come to it at every page. */
#define SHRINK_AHEAD_PAGES 4096u

static uint64_t user_refusals;

uint64_t mem_user_refusals(void) {
    return user_refusals;
}

/* Who gives memory back when a program wants more than is free: the
 * filesystem's cache, whose idle contents are memory nobody uses. */
static uint32_t (*shrinker)(uint32_t pages);

void mem_set_shrinker(uint32_t (*shrink)(uint32_t pages)) {
    shrinker = shrink;
}

static bool user_pages_are_short(uint32_t npages) {
    return frames.free < npages || frames.free - npages < user_reserve_pages();
}

int mem_alloc_user_pages(uint32_t npages, uint32_t align_pages, phys_t *phys) {
    if (user_pages_are_short(npages) && shrinker != NULL) {
        (void)shrinker(npages + SHRINK_AHEAD_PAGES);
    }
    if (user_pages_are_short(npages)) {
        user_refusals++;
        return KERR_NOMEM;
    }
    return mem_alloc_pages(npages, align_pages, phys);
}

int mem_alloc_user_page_when_plenty(phys_t *phys) {
    if (user_pages_are_short(1)) {
        return KERR_NOMEM; /* the caller goes the long way, where the caches can be asked */
    }
    return mem_alloc_pages(1, 1, phys);
}

static uint64_t runs_made_room_for;

uint64_t mem_runs_made_room_for(void) {
    return runs_made_room_for;
}

int mem_alloc_user_run(uint32_t npages, phys_t *phys) {
    int rc = mem_alloc_user_pages(npages, 1, phys);
    if (rc != KERR_NOMEM || shrinker == NULL || user_pages_are_short(npages)) {
        return rc;
    }
    (void)shrinker(UINT32_MAX);
    rc = mem_alloc_user_pages(npages, 1, phys);
    runs_made_room_for += rc == KERR_OK ? 1u : 0u;
    return rc;
}

int mem_alloc_zeroed_user_page(phys_t *phys) {
    phys_t fresh = 0;
    int rc = mem_alloc_user_pages(1, 1, &fresh);
    volatile uint64_t *to;
    if (rc != KERR_OK) {
        return rc;
    }
    to = mmu_phys_to_virt(fresh);
    for (uint32_t i = 0; i < PAGE_SIZE / sizeof *to; i++) {
        to[i] = 0;
    }
    *phys = fresh;
    return KERR_OK;
}

int mem_free_pages(phys_t phys, uint32_t npages) {
    unsigned long was;
    int rc;
    phys = mmu_frame_of(phys); /* an uncached page's entry holds its alias */
    if (never_reuse) {
        return KERR_OK;
    }
    if (frees_kept_frames(phys, npages, __builtin_return_address(0))) {
        return KERR_INVAL;
    }
    was = enter_the_allocator();
    rc = pmm_free(&frames, phys, npages);
    leave_the_allocator(was);
    return rc;
}

int mem_share_page(phys_t phys) {
    unsigned long was = enter_the_allocator();
    int rc = pmm_share(&frames, mmu_frame_of(phys));
    leave_the_allocator(was);
    return rc;
}

uint32_t mem_page_shares(phys_t phys) {
    unsigned long was = enter_the_allocator();
    uint32_t shares = pmm_shares(&frames, mmu_frame_of(phys));
    leave_the_allocator(was);
    return shares;
}

void *kmalloc(uint32_t bytes) {
    return kheap_alloc(&heap, bytes);
}

void *kzalloc(uint32_t bytes) {
    return kheap_zalloc(&heap, bytes);
}

void kfree(void *p) {
    (void)kheap_free(&heap, p);
}

uint32_t mem_free_pages_count(void) {
    return frames.free;
}

uint32_t mem_total_pages(void) {
    return total_pages;
}
