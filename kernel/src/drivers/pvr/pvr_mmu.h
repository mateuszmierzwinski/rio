/* pvr_mmu — the GPU's page tables (plan C3.1, C3.3): 40 bits of address in
 * pages of 4 KiB, through a catalogue of 1024 (1 GiB each), directories of 512
 * (2 MiB each) and tables of 512. The entries are those of Linux 7.3.9's
 * pvr_mmu.c, which says what the hardware wants of them.
 *
 * Pure: the tables' memory, which the GPU reads past the CPU's caches, comes
 * through ports. Callers hold the kernel lock, and tell the GPU to forget what
 * it has read when `stale` says that there is something to forget.
 *
 * **A table that is emptied is kept until `pvr_mmu_free_unused`**: the GPU may
 * walk through it until it was told. */
#ifndef MINIKERN_DRIVERS_PVR_MMU_H
#define MINIKERN_DRIVERS_PVR_MMU_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

#define PVR_MMU_PAGE 4096u
#define PVR_MMU_SPACE (1ull << 40)

/* How a page is mapped. */
#define PVR_PAGE_READ_ONLY 1u
#define PVR_PAGE_SLC_BYPASS 2u /* past the GPU's own cache */
#define PVR_PAGE_PM_PROTECT 4u /* for its parameter manager and firmware only */

struct pvr_table_memory {
    void *cpu; /* a page of zeroes */
    phys_t phys;
    void *keep; /* the port's own */
};

struct pvr_mmu_ports {
    int (*table)(struct pvr_table_memory *out); /* KERR_OK, or an error and nothing */
    void (*untable)(struct pvr_table_memory *t);
    void *(*alloc)(uint32_t bytes); /* zeroed, or NULL */
    void (*release)(void *p);
};

/* What the GPU must be told to forget, as a set: what Linux flushes when a
 * table of that level changed. */
#define PVR_STALE_TABLE 1u
#define PVR_STALE_DIRECTORY 2u
#define PVR_STALE_CATALOGUE 4u

struct pvr_mmu_node;

struct pvr_mmu {
    const struct pvr_mmu_ports *ports;
    struct pvr_mmu_node *root;
    struct pvr_mmu_node *unused; /* out of the tree, and maybe still walked */
    uint32_t stale;
    uint32_t tables; /* in the tree, the root not counted */
    uint64_t pages;  /* mapped */
};

/* An empty address space; KERR_NOMEM. */
int pvr_mmu_init(struct pvr_mmu *m, const struct pvr_mmu_ports *ports);

/* Frees every table. The GPU must have let go of the space. */
void pvr_mmu_fini(struct pvr_mmu *m);

/* Where the catalogue is: what a context's registers and the firmware get. */
phys_t pvr_mmu_root(const struct pvr_mmu *m);

/* Makes the tables for a range, so that mapping it cannot fail for want of
 * them. KERR_NOMEM, and then nothing is changed; KERR_INVAL for addresses that
 * are no pages or past the space. A range that is then not mapped after all
 * has to be unmapped, or its tables stay. */
int pvr_mmu_prepare(struct pvr_mmu *m, uint64_t at, uint64_t pages);

/* Maps `pages` pages that lie together at `phys` from `at` on, in the place of
 * what was there. All of them or none; errors as above. */
int pvr_mmu_map(struct pvr_mmu *m, uint64_t at, phys_t phys, uint64_t pages, uint32_t flags);

/* Takes the mappings of a range away; what is not mapped is passed over. */
int pvr_mmu_unmap(struct pvr_mmu *m, uint64_t at, uint64_t pages);

/* After the GPU was told to forget: frees the tables that were emptied. */
void pvr_mmu_free_unused(struct pvr_mmu *m);

/* A walk as the GPU does it, through the entries in memory: the entry of each
 * level, 0 from the first that is not valid. KERR_NOENT when the address is
 * not mapped, KERR_FAULT when an entry leads to no table that was made here
 * (the tables are damaged), KERR_INVAL past the space. */
struct pvr_mmu_walk {
    uint32_t pc_index, pd_index, pt_index;
    uint32_t pc_entry;
    uint64_t pd_entry, pt_entry;
    phys_t phys;    /* of the very byte */
    uint32_t flags; /* PVR_PAGE_* */
};
int pvr_mmu_walk(const struct pvr_mmu *m, uint64_t at, struct pvr_mmu_walk *out);

#endif
