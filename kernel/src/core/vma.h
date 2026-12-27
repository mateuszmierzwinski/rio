/* vma — the regions of one user address space: what is mapped where, with
 * which rights. Pages themselves are faulted in lazily by the kernel; this
 * is the bookkeeping that decides whether a fault is legal, and where a new
 * mmap goes. Pure: a sorted array, so it is host-tested.
 *
 * Ranges are half-open [start, end) and page aligned. Adjacent regions with
 * equal rights and flags are merged, which keeps Go's mmap/mprotect/munmap
 * churn from exhausting the array. */
#ifndef MINIKERN_CORE_VMA_H
#define MINIKERN_CORE_VMA_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

/* Regions a process may have, which is Linux's limit (`vm.max_map_count`): a
 * Vulkan program maps each of its buffers by itself, and one of Khronos' tests
 * has thousands. The first ones are in the set; more are in memory asked for. */
#define VMA_MAX 65530u
#define VMA_FEW 512u
#define VMA_PAGE 4096u

/* prot is Linux PROT_* (1 read, 2 write, 4 exec; 0 = reserved, no access). */
#define VMA_GROWSDOWN 1u  /* the main stack: not merged with neighbours */
#define VMA_HUGE 2u       /* asked for in 2 MiB pages, and backed in them */
/* `MAP_SHARED` of a device: the pages are the device's own frames, the same
 * ones in every process that maps it — never copied, never swapped. */
#define VMA_SHARED 4u
/* Never to be made writable: a `MAP_SHARED` view of a file on disk opened
 * read-only, served as the private mapping it cannot tell apart from (nothing
 * can write through it), and refused `mprotect(PROT_WRITE)` as Linux refuses
 * it for the shared mapping it stands for. */
#define VMA_NOWRITE 8u

struct vma {
    virt_t start;
    virt_t end;
    uint32_t prot;
    uint32_t flags;
    /* What a file-backed mapping reads from, and where in it this region
     * starts. **The core carries them and never looks inside**: the pointer
     * is the kernel's file object, the kernel owns the reference that keeps
     * it alive, and nothing here dereferences it — which is what lets this
     * file stay pure and host-tested while the mapping it describes reaches
     * a disk. NULL for an anonymous mapping, which is most of them. */
    void *file;
    uint64_t offset;
};

struct vma_block; /* a set's regions, once they are too many for `few` */

/* **Never copied by assignment**: `v` points into the set itself. All zeroes is
 * an empty one. */
struct vma_set {
    struct vma *v; /* `few`, or the newest block */
    uint32_t n;
    uint32_t room;
    struct vma_block *blocks;
    struct vma few[VMA_FEW];
};

/* Where more room comes from. Without it a set holds VMA_FEW. */
void vma_set_memory(void *(*alloc)(uint32_t bytes), void (*release)(void *p));

/* Empties a set and gives its memory back. What its regions hold (files) is
 * the caller's to let go of before. */
void vma_clear(struct vma_set *s);

/* Makes `to` the same as `from`, whatever it was. KERR_NOMEM leaves it empty. */
int vma_copy(struct vma_set *to, const struct vma_set *from);

/* The same, and `from` is empty afterwards. It cannot fail. */
void vma_move(struct vma_set *to, struct vma_set *from);

/* The region holding `addr`, or NULL.
 *
 * What demand paging is built on: a fault is only worth backing if the
 * address is **inside a region the process was given**, and the region is
 * what says with which rights. Without this the fault handler would have to
 * ask the page tables, which cannot answer — an unbacked page and an
 * address nobody ever asked for look identical there, and backing the
 * second would turn a wild pointer into a silently working one.
 *
 * Half-open, like every range in this file: `end` is the first address
 * *not* in the region, so an address exactly at `end` belongs to whatever
 * comes next and not to this one.
 *
 * The pointer is into the set and is invalidated by any insert or remove,
 * which is why it is const and why callers read what they need out of it
 * and do not keep it. One kept too long reads another region or an old one,
 * never memory that is no longer the set's: blocks outgrown stay until
 * `vma_clear`. */
const struct vma *vma_find(const struct vma_set *s, virt_t addr);

/* The region holding `addr` made to end at `new_end`, further on: it stays
 * one region, with the one reference to its file it has. KERR_INVAL when no
 * region holds addr, new_end is not past its end or not page-aligned, or the
 * next region stands in the way. This is how a file's mapping grows in
 * place: a second region for the new part could never be joined to the
 * first (file regions are not merged), and the mapping could then not be
 * resized again as one. */
int vma_grow(struct vma_set *s, virt_t addr, virt_t new_end);

/* Adds a region backed by a file: `file` is whatever the kernel wants to
 * find it by, and `offset` is where in it the region begins. */
int vma_insert_backed(struct vma_set *s, virt_t start, virt_t end, uint32_t prot, uint32_t flags,
                      void *file, uint64_t offset);

/* Adds an anonymous region, which is the same thing with nothing behind it.
 * KERR_INVAL when misaligned, empty or overlapping an existing one;
 * KERR_NOMEM when the set is full. */
int vma_insert(struct vma_set *s, virt_t start, virt_t end, uint32_t prot, uint32_t flags);

/* Removes [start, end) from every region it touches, splitting partial
 * ones. Calls gone(ctx, v) for each region actually removed, so the caller
 * can drop the pages and whatever else the region held — the whole region
 * is passed rather than its range, because what has to be let go of may be
 * recorded in it. KERR_NOMEM if a split needs a slot it lacks (nothing is
 * changed then); unmapped holes are not an error.
 *
 * **`gone` is called in the middle of the removal and may only take note**:
 * it must not change the set, nor wait for anything that lets another
 * thread change it. The loop goes on from where it was, and with the set
 * changed under it that is another region's place: a hook that let a file
 * go (which may sleep) made records of live mappings vanish (2026-12-27). */
int vma_remove(struct vma_set *s, virt_t start, virt_t end,
               void (*gone)(void *ctx, const struct vma *v), void *ctx);

/* Sets prot on [start, end). KERR_NOMEM (Linux's answer) when part of the
 * range is unmapped or a split needs a slot it lacks; nothing changes then. */
int vma_protect(struct vma_set *s, virt_t start, virt_t end, uint32_t prot);

/* Whether every byte of [start, end) is outside every region.
 *
 * The question `MAP_FIXED_NOREPLACE` asks, and the reason it exists: before
 * it, the only way for a program to find out whether an address was free
 * was to take it, and a wrong guess cost whatever was there. One region can
 * answer, because the set is sorted and non-overlapping — the first region
 * ending after `start` is the only one that could reach into the range. */
bool vma_range_free(const struct vma_set *s, virt_t start, virt_t end);

/* A free gap of len bytes inside [lo, hi): the highest one below hi, or
 * exactly hint when [hint, hint+len) is free and inside the window.
 * KERR_OK with *addr, or KERR_NOMEM.
 *
 * `align` is the alignment the result must have, in bytes, and 0 or 1 means
 * any. It exists for huge pages: a 2 MiB page can only be mapped at a 2 MiB
 * boundary, so a mapping that wants one has to be *placed* at one — and
 * aligning afterwards is not the same thing, because the aligned address
 * may have walked out of the gap that was found. */
int vma_find_free(const struct vma_set *s, virt_t len, virt_t hint, virt_t lo, virt_t hi,
                  virt_t align, virt_t *addr);

/* Installs what is called with the new half of every file-backed region
 * that is cut: the kernel takes a second reference to the file there, so
 * each half owns one. None by default (the host tests). */
void vma_set_split_hook(void (*hook)(const struct vma *half));

#endif
