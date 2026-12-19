/* pvr_tables — see pvr_tables.h. */
#include "kernel/pvr_tables.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/dmamem.h"
#include "kernel/mem.h"

#define PAGES 64u

struct slab {
    struct dma_mem mem;
    uint64_t used; /* a bit for each page */
    struct slab *next;
};

static struct slab *slabs;

static int more(void) {
    const struct dma_request want = {.name = "pvr_page_tables", .bytes = PAGES * AREA_PAGE};
    struct slab *s = kzalloc(sizeof *s);
    int rc = s == NULL ? KERR_NOMEM : dma_alloc(&want, &s->mem);
    if (rc != KERR_OK) {
        kfree(s);
        return rc;
    }
    s->next = slabs;
    slabs = s;
    return KERR_OK;
}

static struct slab *with_room(void) {
    struct slab *s = slabs;
    while (s != NULL && s->used == ~0ull) {
        s = s->next;
    }
    return s;
}

static int take(struct pvr_table_memory *out) {
    struct slab *s = with_room();
    uint32_t i;
    uint64_t *at;
    if (s == NULL) {
        int rc = more(); /* lets the lock go, so look again */
        s = with_room();
        if (s == NULL) {
            return rc != KERR_OK ? rc : KERR_NOMEM;
        }
    }
    i = (uint32_t)__builtin_ctzll(~s->used);
    at = (uint64_t *)((uint8_t *)s->mem.cpu + (size_t)i * AREA_PAGE);
    for (uint32_t w = 0; w < AREA_PAGE / sizeof *at; w++) {
        ((volatile uint64_t *)at)[w] = 0;
    }
    s->used |= 1ull << i;
    *out = (struct pvr_table_memory){.cpu = at, .phys = dma_address(&s->mem, (uint64_t)i * AREA_PAGE), .keep = s};
    return KERR_OK;
}

static void give(struct pvr_table_memory *t) {
    struct slab *s = t->keep, **link = &slabs;
    uint32_t i = (uint32_t)(((uint8_t *)t->cpu - (uint8_t *)s->mem.cpu) / AREA_PAGE);
    s->used &= ~(1ull << i);
    if (s->used != 0) {
        return;
    }
    while (*link != s) {
        link = &(*link)->next;
    }
    *link = s->next;
    dma_free(&s->mem);
    kfree(s);
}

static void *record(uint32_t bytes) {
    return kzalloc(bytes);
}

const struct pvr_mmu_ports *pvr_tables(void) {
    static const struct pvr_mmu_ports ports = {
        .table = take, .untable = give, .alloc = record, .release = kfree};
    return &ports;
}
