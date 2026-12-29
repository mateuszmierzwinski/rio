/* pvr_mmu — see pvr_mmu.h. */
#include "drivers/pvr/pvr_mmu.h"

#include <stddef.h>

#include "core/errno.h"
#include "pvr_rogue_mmu_defs.h"

#define PC_ENTRIES ROGUE_MMUCTRL_ENTRIES_PC_VALUE
#define PD_ENTRIES ROGUE_MMUCTRL_ENTRIES_PD_VALUE
#define PT_ENTRIES ROGUE_MMUCTRL_ENTRIES_PT_VALUE
#define PT_BYTES (1ull << ROGUE_MMUCTRL_VADDR_PD_INDEX_SHIFT) /* what one table maps */
#define PD_BYTES (1ull << ROGUE_MMUCTRL_VADDR_PC_INDEX_SHIFT)

/* A table, and what it leads to. */
struct pvr_mmu_node {
    struct pvr_table_memory memory;
    struct pvr_mmu_node *parent;
    struct pvr_mmu_node *next; /* among the unused */
    uint32_t index;            /* in the parent */
    uint32_t used;             /* entries that are valid */
    /* **Which entries of a page table are valid, kept beside it**: the table
     * itself is memory past the caches, where a read is a trip to DRAM, and
     * asking it "was this entry set?" for each page made a 16 MiB mapping
     * 14.9 ms in one hold of the kernel lock, the longest hold of a
     * browser's start (plan K4.2, 2026-12-29). */
    uint64_t valid[PT_ENTRIES / 64u];
    struct pvr_mmu_node *child[]; /* not in a page table */
};

/* ── entries ────────────────────────────────────────────────────────────── */

/* Whether page-table entry `i` is valid, by the node's own record; and the record changed. */
static bool is_valid(const struct pvr_mmu_node *t, uint32_t i) {
    return (t->valid[i / 64u] >> (i % 64u) & 1u) != 0;
}

static void set_valid(struct pvr_mmu_node *t, uint32_t i, bool valid) {
    uint64_t bit = 1ull << (i % 64u);
    t->valid[i / 64u] = valid ? (t->valid[i / 64u] | bit) : (t->valid[i / 64u] & ~bit);
}

static uint32_t pc_index(uint64_t at) {
    return (uint32_t)((at & ~ROGUE_MMUCTRL_VADDR_PC_INDEX_CLRMSK) >> ROGUE_MMUCTRL_VADDR_PC_INDEX_SHIFT);
}

static uint32_t pd_index(uint64_t at) {
    return (uint32_t)((at & ~ROGUE_MMUCTRL_VADDR_PD_INDEX_CLRMSK) >> ROGUE_MMUCTRL_VADDR_PD_INDEX_SHIFT);
}

static uint32_t pt_index(uint64_t at) {
    return (uint32_t)((at & ~ROGUE_MMUCTRL_VADDR_PT_INDEX_CLRMSK) >> ROGUE_MMUCTRL_VADDR_PT_INDEX_SHIFT);
}

static uint32_t pc_entry(phys_t directory) {
    return (uint32_t)(directory >> ROGUE_MMUCTRL_PC_DATA_PD_BASE_ALIGNSHIFT)
               << ROGUE_MMUCTRL_PC_DATA_PD_BASE_SHIFT |
           ROGUE_MMUCTRL_PC_DATA_VALID_EN;
}

static uint64_t pd_entry(phys_t table) {
    return (table & ~ROGUE_MMUCTRL_PT_BASE_4KB_RANGE_CLRMSK) | ROGUE_MMUCTRL_PD_DATA_PAGE_SIZE_4KB |
           ROGUE_MMUCTRL_PD_DATA_VALID_EN;
}

static uint64_t pt_entry(phys_t page, uint32_t flags) {
    return (page & ~ROGUE_MMUCTRL_PAGE_4KB_RANGE_CLRMSK) |
           ((flags & PVR_PAGE_READ_ONLY) != 0 ? ROGUE_MMUCTRL_PT_DATA_READ_ONLY_EN : 0) |
           ((flags & PVR_PAGE_SLC_BYPASS) != 0 ? ROGUE_MMUCTRL_PT_DATA_SLC_BYPASS_CTRL_EN : 0) |
           ((flags & PVR_PAGE_PM_PROTECT) != 0 ? ROGUE_MMUCTRL_PT_DATA_PM_META_PROTECT_EN : 0) |
           ROGUE_MMUCTRL_PT_DATA_VALID_EN;
}

/* What was written before is there before the entry that leads to it. */
static void publish(void) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

static volatile uint64_t *entries(const struct pvr_mmu_node *n) {
    return n->memory.cpu;
}

/* Entry i of a catalogue or a directory: which of the two is the parent's
 * absence. */
static void lead_to(struct pvr_mmu_node *n, uint32_t i, const struct pvr_mmu_node *child) {
    publish();
    if (n->parent == NULL) {
        ((volatile uint32_t *)n->memory.cpu)[i] = child == NULL ? 0 : pc_entry(child->memory.phys);
    } else {
        entries(n)[i] = child == NULL ? 0 : pd_entry(child->memory.phys);
    }
}

/* ── tables ─────────────────────────────────────────────────────────────── */

static struct pvr_mmu_node *make_node(struct pvr_mmu *m, uint32_t children) {
    struct pvr_mmu_node *n =
        m->ports->alloc((uint32_t)(sizeof *n + children * sizeof n->child[0]));
    if (n != NULL && m->ports->table(&n->memory) != KERR_OK) {
        m->ports->release(n);
        n = NULL;
    }
    return n;
}

static void free_node(struct pvr_mmu *m, struct pvr_mmu_node *n) {
    m->ports->untable(&n->memory);
    m->ports->release(n);
}

int pvr_mmu_init(struct pvr_mmu *m, const struct pvr_mmu_ports *ports) {
    *m = (struct pvr_mmu){.ports = ports};
    m->root = make_node(m, PC_ENTRIES);
    return m->root == NULL ? KERR_NOMEM : KERR_OK;
}

phys_t pvr_mmu_root(const struct pvr_mmu *m) {
    return m->root->memory.phys;
}

/* The table behind entry i of n, made when it is not there. */
static struct pvr_mmu_node *child_of(struct pvr_mmu *m, struct pvr_mmu_node *n, uint32_t i) {
    struct pvr_mmu_node *c = n->child[i];
    if (c != NULL) {
        return c;
    }
    c = make_node(m, n->parent == NULL ? PD_ENTRIES : 0);
    if (c == NULL) {
        return NULL;
    }
    c->parent = n;
    c->index = i;
    n->child[i] = c;
    n->used++;
    lead_to(n, i, c);
    m->tables++;
    m->stale |= n->parent == NULL ? PVR_STALE_CATALOGUE : PVR_STALE_DIRECTORY;
    return c;
}

/* Takes n out of the tree when nothing is left in it, and what that empties
 * above it; never the root. */
static void retire_if_empty(struct pvr_mmu *m, struct pvr_mmu_node *n) {
    while (n->used == 0 && n->parent != NULL) {
        struct pvr_mmu_node *up = n->parent;
        lead_to(up, n->index, NULL);
        up->child[n->index] = NULL;
        up->used--;
        m->tables--;
        m->stale |= up->parent == NULL ? PVR_STALE_CATALOGUE : PVR_STALE_DIRECTORY;
        n->next = m->unused;
        m->unused = n;
        n = up;
    }
}

/* ── mappings ───────────────────────────────────────────────────────────── */

static bool range_ok(uint64_t at, uint64_t pages) {
    return at % PVR_MMU_PAGE == 0 && pages != 0 && at < PVR_MMU_SPACE &&
           pages <= (PVR_MMU_SPACE - at) / PVR_MMU_PAGE;
}

/* The page table of `at`, if there is one. */
static struct pvr_mmu_node *table_at(const struct pvr_mmu *m, uint64_t at) {
    const struct pvr_mmu_node *directory = m->root->child[pc_index(at)];
    return directory == NULL ? NULL : directory->child[pd_index(at)];
}

/* From `at` to where the next page table begins. */
static uint64_t to_the_next_table(uint64_t at, uint64_t end) {
    uint64_t next = (at / PT_BYTES + 1u) * PT_BYTES;
    return next < end ? next : end;
}

/* Clears [at, end) in the one table it lies in; returns how many were there. */
static uint32_t clear_in(const struct pvr_mmu *m, uint64_t at, uint64_t end) {
    struct pvr_mmu_node *t = table_at(m, at);
    uint32_t n = 0;
    for (; t != NULL && at < end; at += PVR_MMU_PAGE) {
        if (is_valid(t, pt_index(at))) {
            entries(t)[pt_index(at)] = 0;
            set_valid(t, pt_index(at), false);
            t->used--;
            n++;
        }
    }
    return n;
}

int pvr_mmu_unmap(struct pvr_mmu *m, uint64_t at, uint64_t pages) {
    uint64_t end = at + pages * PVR_MMU_PAGE, next;
    if (!range_ok(at, pages)) {
        return KERR_INVAL;
    }
    for (; at < end; at = next) {
        struct pvr_mmu_node *t = table_at(m, at);
        uint32_t gone;
        next = to_the_next_table(at, end);
        if (m->root->child[pc_index(at)] == NULL) {
            next = (at / PD_BYTES + 1u) * PD_BYTES; /* nothing in this whole GiB */
            continue;
        }
        gone = clear_in(m, at, next);
        m->pages -= gone;
        m->stale |= gone != 0 ? PVR_STALE_TABLE : 0;
        if (t != NULL) {
            retire_if_empty(m, t);
        }
    }
    return KERR_OK;
}

/* The page table of `at`, made when it is not there. */
static struct pvr_mmu_node *make_table_at(struct pvr_mmu *m, uint64_t at) {
    struct pvr_mmu_node *d = child_of(m, m->root, pc_index(at));
    struct pvr_mmu_node *t = d == NULL ? NULL : child_of(m, d, pd_index(at));
    if (t == NULL && d != NULL) {
        retire_if_empty(m, d);
    }
    return t;
}

int pvr_mmu_prepare(struct pvr_mmu *m, uint64_t at, uint64_t pages) {
    uint64_t end = at + pages * PVR_MMU_PAGE;
    if (!range_ok(at, pages)) {
        return KERR_INVAL;
    }
    for (uint64_t now = at; now < end; now = to_the_next_table(now, end)) {
        if (make_table_at(m, now) == NULL) {
            for (uint64_t back = at; back < now; back = to_the_next_table(back, end)) {
                retire_if_empty(m, table_at(m, back));
            }
            return KERR_NOMEM;
        }
    }
    return KERR_OK;
}

int pvr_mmu_map(struct pvr_mmu *m, uint64_t at, phys_t phys, uint64_t pages, uint32_t flags) {
    uint64_t end = at + pages * PVR_MMU_PAGE;
    int rc = phys % PVR_MMU_PAGE != 0 || phys >= PVR_MMU_SPACE || pages > (PVR_MMU_SPACE - phys) / PVR_MMU_PAGE
                 ? KERR_INVAL
                 : pvr_mmu_prepare(m, at, pages);
    if (rc != KERR_OK) {
        return rc;
    }
    for (; at < end; at += PVR_MMU_PAGE, phys += PVR_MMU_PAGE) {
        struct pvr_mmu_node *t = table_at(m, at);
        bool was = is_valid(t, pt_index(at));
        entries(t)[pt_index(at)] = pt_entry(phys, flags);
        set_valid(t, pt_index(at), true);
        t->used += was ? 0 : 1u;
        m->pages += was ? 0 : 1u;
    }
    m->stale |= PVR_STALE_TABLE;
    publish();
    return KERR_OK;
}

void pvr_mmu_free_unused(struct pvr_mmu *m) {
    while (m->unused != NULL) {
        struct pvr_mmu_node *n = m->unused;
        m->unused = n->next;
        free_node(m, n);
    }
}

void pvr_mmu_fini(struct pvr_mmu *m) {
    if (m->root == NULL) {
        return;
    }
    for (uint32_t i = 0; i < PC_ENTRIES; i++) {
        struct pvr_mmu_node *d = m->root->child[i];
        for (uint32_t j = 0; d != NULL && j < PD_ENTRIES; j++) {
            if (d->child[j] != NULL) {
                free_node(m, d->child[j]);
            }
        }
        if (d != NULL) {
            free_node(m, d);
        }
    }
    pvr_mmu_free_unused(m);
    free_node(m, m->root);
    *m = (struct pvr_mmu){0};
}

/* ── the walk ───────────────────────────────────────────────────────────── */

static uint32_t flags_of(uint64_t entry) {
    return ((entry & ROGUE_MMUCTRL_PT_DATA_READ_ONLY_EN) != 0 ? PVR_PAGE_READ_ONLY : 0) |
           ((entry & ROGUE_MMUCTRL_PT_DATA_SLC_BYPASS_CTRL_EN) != 0 ? PVR_PAGE_SLC_BYPASS : 0) |
           ((entry & ROGUE_MMUCTRL_PT_DATA_PM_META_PROTECT_EN) != 0 ? PVR_PAGE_PM_PROTECT : 0);
}

/* The table behind the entry of the catalogue or of a directory. */
static int follow(uint64_t entry, uint64_t should_be, uint64_t valid) {
    if ((entry & valid) == 0) {
        return KERR_NOENT;
    }
    return entry == should_be ? KERR_OK : KERR_FAULT;
}

static int find_table(const struct pvr_mmu *m, struct pvr_mmu_walk *out, const struct pvr_mmu_node **table) {
    const struct pvr_mmu_node *d = m->root->child[out->pc_index], *t;
    int rc;
    out->pc_entry = ((const volatile uint32_t *)m->root->memory.cpu)[out->pc_index];
    rc = follow(out->pc_entry, d == NULL ? 0 : pc_entry(d->memory.phys), ROGUE_MMUCTRL_PC_DATA_VALID_EN);
    if (rc != KERR_OK) {
        return rc;
    }
    t = d->child[out->pd_index];
    out->pd_entry = entries(d)[out->pd_index];
    *table = t;
    return follow(out->pd_entry, t == NULL ? 0 : pd_entry(t->memory.phys), ROGUE_MMUCTRL_PD_DATA_VALID_EN);
}

int pvr_mmu_walk(const struct pvr_mmu *m, uint64_t at, struct pvr_mmu_walk *out) {
    const struct pvr_mmu_node *t = NULL;
    int rc;
    *out = (struct pvr_mmu_walk){.pc_index = pc_index(at), .pd_index = pd_index(at), .pt_index = pt_index(at)};
    if (at >= PVR_MMU_SPACE) {
        return KERR_INVAL;
    }
    rc = find_table(m, out, &t);
    if (rc != KERR_OK) {
        return rc;
    }
    out->pt_entry = entries(t)[out->pt_index];
    if ((out->pt_entry & ROGUE_MMUCTRL_PT_DATA_VALID_EN) == 0) {
        return KERR_NOENT;
    }
    out->phys = (out->pt_entry & ~ROGUE_MMUCTRL_PAGE_4KB_RANGE_CLRMSK) | (at % PVR_MMU_PAGE);
    out->flags = flags_of(out->pt_entry);
    return KERR_OK;
}
