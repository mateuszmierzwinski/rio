/* mem — the kernel's live memory: physical frames, and objects.
 *
 * `core/pmm.h` and `core/kheap.h` are pure and host-tested; this is the one
 * instance of each, built over the memory the device tree described, with
 * everything that must not be handed out reserved first.
 *
 * **Every page starts out used**, and the boot code releases what is really
 * free. A forgotten reservation therefore loses memory rather than handing
 * out memory something else is already using, which is the only direction
 * this kind of mistake may fail in.
 */
#ifndef MINIKERN_KERNEL_MEM_H
#define MINIKERN_KERNEL_MEM_H

#include <stdbool.h>
#include <stdint.h>

#include "core/bootinfo.h"
#include "core/pmm.h"
#include "core/ports.h"
#include "core/types.h"

/* Builds the frame allocator and the heap over the RAM the boot info
 * describes, reserving the kernel image, the device tree and the page-table
 * arena. Returns KERR_OK, or KERR_NOMEM when the bitmap itself does not fit
 * in the space reserved for it. */
int mem_init(const struct bootinfo *info, phys_t arena_base, uint64_t arena_bytes);

/* Keeps a physical range out of the allocator's hands, before it has handed
 * anything out.
 *
 * For memory somebody else put there and the kernel must not step on: a
 * program the boot loader fetched into DRAM before `booti`. It has to be
 * called between `mem_init` and the first allocation, which is why it is a
 * separate call rather than another argument — the caller that knows about
 * the range is the composition root, and it learns of it from the command
 * line. */
void mem_reserve_range(phys_t base, uint64_t bytes);

/* Frames. `align_pages` of 0 or 1 means any alignment. */
int mem_alloc_pages(uint32_t npages, uint32_t align_pages, phys_t *phys);

/* Frames for **user memory**: refused (KERR_NOMEM, counted) when they would
 * take free memory into the kernel's reserve, so exhaustion by a process
 * ends that process and never starves the kernel. */
int mem_alloc_user_pages(uint32_t npages, uint32_t align_pages, phys_t *phys);

/* A run of `npages` frames for user memory, **also when enough is free and
 * no run of it is that long**: the caches' clean pages are single frames all
 * over memory, so they are given up and the run asked for again. (A mapped
 * file is one run, kernel/filecache.c: after some hours a 235 MiB library
 * found none with 5.7 GiB free.) */
int mem_alloc_user_run(uint32_t npages, phys_t *phys);

/* How often a run was only found after the caches gave their pages up. */
uint64_t mem_runs_made_room_for(void);

/* One such frame, full of zeroes: for an object programs will map. */
int mem_alloc_zeroed_user_page(phys_t *phys);

/* One page for a program when memory is not short, and KERR_NOMEM without
 * asking anybody to give memory back when it is: for a path that holds no
 * kernel lock and so may not call the caches (plan K4.3, step 4b). */
int mem_alloc_user_page_when_plenty(phys_t *phys);
uint64_t mem_user_refusals(void);

/* Names who is asked for memory before a user allocation is refused: called
 * with the pages wanted, answers how many it freed, and must not sleep. */
void mem_set_shrinker(uint32_t (*shrink)(uint32_t pages));

/* The frame allocator itself, for the counters it keeps about its own
 * answers — see `pmm_double_allocations`. */
const struct pmm *mem_frames(void);

/* Times two harts were inside the frame allocator at once. The kernel lock
 * is what makes that impossible; any value but zero means it does not. */
uint32_t mem_allocator_collisions(void);

/* How often the allocator's own lock was taken, and how often a hart had to
 * wait for it (plan K4.3, step 4a). */
void mem_allocator_lock_counts(uint64_t *takes, uint64_t *waits);

/* Pages the kernel heap has taken from the frame allocator and given back.
 * The heap and user mappings draw on one pool, so a page the heap gives
 * back while something still points into it returns as somebody's fresh
 * anonymous memory. */
void mem_heap_traffic(uint64_t *taken, uint64_t *given_back);

/* Stops the kernel heap returning pages to the frame allocator, so that a
 * page it has finished with can never become a user page. It leaks, and it
 * is a diagnostic: see `mem.c`. */
void mem_heap_keep_pages(bool on);

/* Stops a frame ever being handed out twice: a free becomes a leak. The
 * diagnostic that separates "a page with two owners" from everything else
 * in the §0 hunt, because both kinds of two-owner bug need reuse. */
void mem_never_reuse(bool on);

/* Where the machine's frames start, which the alias audit needs to index an
 * array by frame (`mem_total_pages` above says how many there are). */
phys_t mem_base_address(void);
int mem_free_pages(phys_t phys, uint32_t npages);

/* Says that one more address space is using this frame, so freeing it once
 * does not take it away from the other. See `pmm_share`. */
int mem_share_page(phys_t phys);

/* How many address spaces hold a frame. 1 for an ordinary allocation. */
uint32_t mem_page_shares(phys_t phys);

/* Kernel objects, from the heap over those frames. */
void *kmalloc(uint32_t bytes);
void *kzalloc(uint32_t bytes);

/* kfree for a block nobody else can reach: a big one is given back
 * KFREE_PIECE_PAGES at a time with `between` called between pieces, which may
 * let the kernel lock go (a program's image was 11 ms of the lock in one free,
 * plan K4). */
#define KFREE_PIECE_PAGES 256u
void kfree(void *p);

/* What is left, in whole pages, and what there was to begin with. For the
 * boot log and for a test that wants to prove nothing leaked. */
uint32_t mem_free_pages_count(void);

/* Whether any of [phys, phys+bytes) is the firmware's, the kernel image's or
 * the page-table arena's: frames no allocation may ever return. */
bool mem_range_is_kept(phys_t phys, uint64_t bytes);
uint32_t mem_total_pages(void);

#endif
