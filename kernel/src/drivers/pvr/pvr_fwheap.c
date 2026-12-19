/* pvr_fwheap — see pvr_fwheap.h. */
#include "drivers/pvr/pvr_fwheap.h"

#include <stdbool.h>

#include "core/errno.h"
#include "pvr_rogue_mips.h"

void pvr_fwheap_init(struct pvr_fwheap *h, volatile uint32_t *table) {
    *h = (struct pvr_fwheap){.table = table};
}

static bool is_taken(const struct pvr_fwheap *h, uint32_t page) {
    return (h->taken[page / 64u] >> (page % 64u) & 1u) != 0;
}

static void mark(struct pvr_fwheap *h, uint32_t page, uint32_t pages) {
    for (uint32_t i = page; i < page + pages; i++) {
        h->taken[i / 64u] |= 1ull << (i % 64u);
    }
    h->pages += pages;
}

/* Where the gap that begins at `page` ends. */
static uint32_t gap_end(const struct pvr_fwheap *h, uint32_t page) {
    while (page < PVR_FWHEAP_GENERAL_PAGES && !is_taken(h, page)) {
        page++;
    }
    return page;
}

int pvr_fwheap_take(struct pvr_fwheap *h, uint32_t pages, uint32_t *page) {
    uint32_t best = PVR_FWHEAP_GENERAL_PAGES + 1u, end;
    for (uint32_t at = 0; at < PVR_FWHEAP_GENERAL_PAGES; at = end + 1u) {
        end = gap_end(h, at);
        if (end - at >= pages && end - at < best) {
            best = end - at;
            *page = at;
        }
    }
    if (pages == 0 || best > PVR_FWHEAP_GENERAL_PAGES) {
        return pages == 0 ? KERR_INVAL : KERR_NOMEM;
    }
    mark(h, *page, pages);
    return KERR_OK;
}

int pvr_fwheap_take_at(struct pvr_fwheap *h, uint32_t page, uint32_t pages) {
    if (pages == 0 || page >= PVR_FWHEAP_PAGES || pages > PVR_FWHEAP_PAGES - page) {
        return KERR_INVAL;
    }
    for (uint32_t i = page; i < page + pages; i++) {
        if (is_taken(h, i)) {
            return KERR_EXIST;
        }
    }
    mark(h, page, pages);
    return KERR_OK;
}

void pvr_fwheap_enter(struct pvr_fwheap *h, uint32_t page, phys_t phys) {
    uint32_t pfn = (uint32_t)(phys >> ROGUE_MIPSFW_ADDR_TO_ENTRYLO_PFN_RSHIFT);
    h->table[page] = (pfn & ROGUE_MIPSFW_ENTRYLO_PFN_MASK_ABOVE_32BIT) | ROGUE_MIPSFW_ENTRYLO_DVG_UNCACHED;
}

void pvr_fwheap_give(struct pvr_fwheap *h, uint32_t page, uint32_t pages) {
    for (uint32_t i = page; i < page + pages && i < PVR_FWHEAP_PAGES; i++) {
        if (is_taken(h, i)) {
            h->table[i] = 0;
            h->taken[i / 64u] &= ~(1ull << (i % 64u));
            h->pages--;
        }
    }
}
